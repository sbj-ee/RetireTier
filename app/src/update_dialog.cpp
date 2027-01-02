#include "update_dialog.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSizePolicy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QSysInfo>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <filesystem>

#include "retiretier/version.hpp"

namespace retiretier::app {

namespace {

constexpr int kMetadataTimeoutMs = 30000;
constexpr int kDownloadInactivityTimeoutMs = 60000;
constexpr int kMaxRedirects = 5;

const QString kInstalledBinary = QStringLiteral("/usr/bin/retiretier");
// Absolute paths only: never whatever "pkexec" $PATH resolves first. The
// helper ships in the .deb (app/linux/install-update); as root it copies the
// package somewhere only root can write and checks its SHA-256 again before
// apt reads it.
const QString kPkexecPath = QStringLiteral("/usr/bin/pkexec");
const QString kInstallHelperPath = QStringLiteral("/usr/lib/retiretier/install-update");
const QString kSkippedVersionKey = QStringLiteral("updates/skipped_version");

QString format_bytes(qint64 bytes) {
  if (bytes < 0) return QStringLiteral("0 B");
  if (bytes < 1024) return QStringLiteral("%1 B").arg(bytes);
  const double kb = static_cast<double>(bytes) / 1024.0;
  if (kb < 1024.0) return QStringLiteral("%1 KB").arg(kb, 0, 'f', 1);
  const double mb = kb / 1024.0;
  if (mb < 1024.0) return QStringLiteral("%1 MB").arg(mb, 0, 'f', 1);
  const double gb = mb / 1024.0;
  return QStringLiteral("%1 GB").arg(gb, 0, 'f', 2);
}

class QtNetworkUpdateTransport final : public QObject, public UpdateTransport {
 public:
  explicit QtNetworkUpdateTransport(QObject* parent = nullptr)
      : QObject(parent), nam_(new QNetworkAccessManager(this)) {}

  void get(const QUrl& url, int timeout_ms,
           std::function<void(UpdateFetchResult)> done) override {
    get_with_progress(url, timeout_ms, {}, std::move(done));
  }

  void get_with_progress(const QUrl& url, int timeout_ms, UpdateProgressCallback progress,
                         std::function<void(UpdateFetchResult)> done) override {
    cancel();
    fetch_with_redirects(url, timeout_ms, 0, std::move(progress), std::move(done));
  }

  void cancel() override {
    if (timeout_timer_) {
      timeout_timer_->stop();
      timeout_timer_->deleteLater();
      timeout_timer_ = nullptr;
    }
    if (active_reply_) {
      active_reply_->abort();
      active_reply_->deleteLater();
      active_reply_ = nullptr;
    }
  }

 private:
  void fetch_with_redirects(const QUrl& url, int timeout_ms, int redirects,
                            UpdateProgressCallback progress,
                            std::function<void(UpdateFetchResult)> done) {
    const std::string url_str = url.toString().toStdString();
    if (!is_allowed_update_url(url_str)) {
      done({false, {}, tr("Blocked update URL outside GitHub release hosts: %1").arg(url.toString())});
      return;
    }
    if (redirects > kMaxRedirects) {
      done({false, {}, tr("Too many redirects while fetching update data.")});
      return;
    }

    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("RetireTier/%1").arg(QString::fromLatin1(kVersion)));
    if (url.host().compare(QStringLiteral("api.github.com"), Qt::CaseInsensitive) == 0) {
      req.setRawHeader("Accept", "application/vnd.github+json");
    }
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);

    QNetworkReply* reply = nam_->get(req);
    active_reply_ = reply;

    timeout_timer_ = new QTimer(this);
    timeout_timer_->setSingleShot(true);
    connect(timeout_timer_, &QTimer::timeout, this, [this, reply]() {
      if (active_reply_ == reply) {
        timed_out_ = true;
        reply->abort();
      }
    });
    timed_out_ = false;
    timeout_timer_->start(timeout_ms);

    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, reply, timeout_ms, progress](qint64 received, qint64 total) {
              if (active_reply_ == reply && timeout_timer_) {
                timeout_timer_->start(timeout_ms);  // reset inactivity timer on data
              }
              if (progress) {
                progress(received, total);
              }
            });

    connect(reply, &QNetworkReply::finished, this,
            [this, reply, timeout_ms, redirects, progress = std::move(progress),
             done = std::move(done)]() mutable {
              if (timeout_timer_) {
                timeout_timer_->stop();
                timeout_timer_->deleteLater();
                timeout_timer_ = nullptr;
              }
              if (active_reply_ == reply) {
                active_reply_ = nullptr;
              }
              const QVariant redir = reply->attribute(QNetworkRequest::RedirectionTargetAttribute);
              if (redir.isValid() && reply->error() == QNetworkReply::NoError) {
                const QUrl next = reply->url().resolved(redir.toUrl());
                reply->deleteLater();
                fetch_with_redirects(next, timeout_ms, redirects + 1, std::move(progress),
                                     std::move(done));
                return;
              }

              UpdateFetchResult result;
              const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
              if (timed_out_) {
                result.ok = false;
                result.error = tr("Update request timed out.");
              } else if (reply->error() == QNetworkReply::OperationCanceledError) {
                result.ok = false;
                result.error = tr("Download cancelled.");
              } else if (reply->error() != QNetworkReply::NoError) {
                result.ok = false;
                result.error = reply->errorString();
              } else if (status < 200 || status >= 300) {
                result.ok = false;
                result.error = tr("GitHub returned HTTP %1.").arg(status);
              } else {
                result.ok = true;
                result.body = reply->readAll();
              }
              reply->deleteLater();
              done(std::move(result));
            });
  }

  QNetworkAccessManager* nam_ = nullptr;
  QNetworkReply* active_reply_ = nullptr;
  QTimer* timeout_timer_ = nullptr;
  bool timed_out_ = false;
};

}  // namespace

std::shared_ptr<UpdateTransport> make_qt_update_transport(QObject* parent) {
  return std::make_shared<QtNetworkUpdateTransport>(parent);
}

QStringList UpdateDialog::linux_install_command(const QString& deb_path,
                                                const QString& expected_sha256) {
  return {kPkexecPath, kInstallHelperPath, QFileInfo(deb_path).absoluteFilePath(),
          expected_sha256.toLower()};
}

QString UpdateDialog::stage_verified_package(const QString& path, const QString& expected_sha256,
                                             QTemporaryDir& into, QString* error_out) {
  auto fail = [error_out](const QString& why) {
    if (error_out) *error_out = why;
    return QString();
  };
  if (!into.isValid()) {
    return fail(tr("Couldn't create a private folder for the package."));
  }
  // QTemporaryDir creates it 0700; enforce explicitly.
  QFile::setPermissions(into.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                         QFileDevice::ExeOwner);
  const QString dest = QDir(into.path()).filePath(QFileInfo(path).fileName());
  if (!QFile::copy(path, dest)) {
    return fail(tr("Couldn't copy the verified package to %1.").arg(into.path()));
  }
  QFile::setPermissions(dest, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                  QFileDevice::ReadGroup | QFileDevice::ReadOther);
  const auto actual = sha256_file_hex(std::filesystem::path(QFile::encodeName(dest).constData()));
  if (expected_sha256.isEmpty() || !actual ||
      QString::fromStdString(*actual).compare(expected_sha256, Qt::CaseInsensitive) != 0) {
    QFile::remove(dest);
    return fail(tr("The package changed after it was verified, so it was not installed."));
  }
  return QFileInfo(dest).absoluteFilePath();
}

QString UpdateDialog::format_download_progress(qint64 received, qint64 total) {
  if (total > 0) {
    const qint64 clamped = std::clamp<qint64>(received, 0, total);
    const int pct = static_cast<int>((clamped * 100) / total);
    return tr("%1 / %2 (%3%)").arg(format_bytes(clamped), format_bytes(total)).arg(pct);
  }
  if (received > 0) {
    return tr("%1 downloaded").arg(format_bytes(received));
  }
  return tr("Connecting\u2026");
}


namespace {
const QString kStartupCheckKey = QStringLiteral("updates/check_at_startup");
const QString kLastStartupCheckKey = QStringLiteral("updates/last_startup_check");
const QString kMigrationKey = QStringLiteral("privacy/update_checks_default_on_migrated");
const QString kAllowUpdateChecksKey = QStringLiteral("privacy/allow_update_checks");
constexpr qint64 kStartupCheckIntervalSecs = 24LL * 60 * 60;
}  // namespace

void UpdateDialog::migrate_update_check_settings() {
  QSettings s;
  if (s.value(kMigrationKey, false).toBool()) return;
  // A missing privacy/allow_update_checks means the user never saved Privacy
  // Preferences, so the new default (on) applies. A stored value is kept:
  // stored false stays off, stored true stays on. The marker makes this run
  // once, so a later explicit off is not turned back on.
  if (!s.contains(kAllowUpdateChecksKey)) {
    s.setValue(kAllowUpdateChecksKey, true);
  }
  if (!s.contains(kStartupCheckKey)) {
    s.setValue(kStartupCheckKey, true);
  }
  s.setValue(kMigrationKey, true);
}

bool UpdateDialog::startup_update_check_enabled() {
  return QSettings().value(kStartupCheckKey, true).toBool();
}

void UpdateDialog::set_startup_update_check_enabled(bool enabled) {
  QSettings().setValue(kStartupCheckKey, enabled);
}

bool UpdateDialog::startup_update_check_due(const QDateTime& now) {
  const QVariant stored = QSettings().value(kLastStartupCheckKey);
  if (!stored.isValid()) return true;
  const QDateTime last = stored.toDateTime();
  if (!last.isValid()) return true;
  const qint64 elapsed = last.secsTo(now);
  if (elapsed < 0) return true;  // clock moved backwards
  return elapsed >= kStartupCheckIntervalSecs;
}

void UpdateDialog::record_startup_update_check(const QDateTime& now) {
  QSettings().setValue(kLastStartupCheckKey, now);
}

QString UpdateDialog::skipped_version() {
  return QSettings().value(kSkippedVersionKey).toString();
}

void UpdateDialog::set_skipped_version(const QString& tag) {
  if (tag.isEmpty()) {
    QSettings().remove(kSkippedVersionKey);
  } else {
    QSettings().setValue(kSkippedVersionKey, tag);
  }
}

UpdateDialog::UpdateDialog(const PrivacyPolicy& policy,
                           std::shared_ptr<UpdateTransport> transport,
                           const QString& current_version,
                           const QString& download_dir,
                           QWidget* parent)
    : QDialog(parent),
      policy_(policy),
      transport_(std::move(transport)),
      current_version_(current_version),
      download_dir_(download_dir) {
  setObjectName(QStringLiteral("updateDialog"));
  setWindowTitle(tr("Check for Updates"));
  setMinimumWidth(520);
  resize(600, 440);

  if (download_dir_.isEmpty()) {
    download_dir_ = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (download_dir_.isEmpty()) download_dir_ = QDir::tempPath();
  }

  auto* layout = new QVBoxLayout(this);
  layout->setSpacing(10);

  heading_label_ = new QLabel(this);
  heading_label_->setObjectName(QStringLiteral("updateHeading"));
  heading_label_->setWordWrap(true);
  // Keep the text at the top of the label so a taller dialog never leaves a
  // gap between the heading and the line below it.
  heading_label_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  heading_label_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  layout->addWidget(heading_label_);

  subheading_label_ = new QLabel(this);
  subheading_label_->setObjectName(QStringLiteral("updateSubheading"));
  subheading_label_->setWordWrap(true);
  subheading_label_->setOpenExternalLinks(true);
  subheading_label_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  subheading_label_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  subheading_label_->hide();
  layout->addWidget(subheading_label_);

  notes_view_ = new QTextBrowser(this);
  notes_view_->setObjectName(QStringLiteral("releaseNotes"));
  // Links in release notes open in the browser only if they use https.
  notes_view_->setOpenLinks(false);
  connect(notes_view_, &QTextBrowser::anchorClicked, this, [](const QUrl& url) {
    if (url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0) {
      QDesktopServices::openUrl(url);
    }
  });
  notes_view_->setMinimumSize(460, 200);
  notes_view_->hide();
  layout->addWidget(notes_view_, 1);

  status_label_ = new QLabel(this);
  status_label_->setObjectName(QStringLiteral("updateStatus"));
  status_label_->setWordWrap(true);
  status_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  status_label_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  status_label_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
  layout->addWidget(status_label_);

  progress_bar_ = new QProgressBar(this);
  progress_bar_->setObjectName(QStringLiteral("updateProgressBar"));
  progress_bar_->setTextVisible(true);
  progress_bar_->hide();
  layout->addWidget(progress_bar_);

  install_note_label_ = new QLabel(this);
  install_note_label_->setObjectName(QStringLiteral("updateInstallNote"));
  install_note_label_->setWordWrap(true);
  install_note_label_->hide();
  layout->addWidget(install_note_label_);

  auto* buttons = new QHBoxLayout();
  privacy_button_ = new QPushButton(tr("Open Privacy Preferences\u2026"), this);
  privacy_button_->setObjectName(QStringLiteral("update_privacy_button"));
  open_folder_button_ = new QPushButton(tr("Open Download Folder"), this);
  open_folder_button_->setObjectName(QStringLiteral("openFolderButton"));
  open_release_button_ = new QPushButton(tr("Open Release Page"), this);
  open_release_button_->setObjectName(QStringLiteral("openReleaseButton"));
  skip_button_ = new QPushButton(tr("&Skip This Version"), this);
  skip_button_->setObjectName(QStringLiteral("skipButton"));
  retry_button_ = new QPushButton(tr("&Retry"), this);
  retry_button_->setObjectName(QStringLiteral("retryButton"));
  install_button_ = new QPushButton(tr("&Install"), this);
  install_button_->setObjectName(QStringLiteral("installButton"));
  restart_button_ = new QPushButton(tr("&Restart Now"), this);
  restart_button_->setObjectName(QStringLiteral("restartButton"));
  close_button_ = new QPushButton(tr("Close"), this);
  close_button_->setObjectName(QStringLiteral("closeButton"));

  privacy_button_->hide();
  open_folder_button_->hide();
  open_release_button_->hide();
  skip_button_->hide();
  retry_button_->hide();
  install_button_->hide();
  restart_button_->hide();

  buttons->addWidget(privacy_button_);
  buttons->addWidget(open_folder_button_);
  buttons->addWidget(open_release_button_);
  buttons->addWidget(skip_button_);
  buttons->addStretch(1);
  buttons->addWidget(retry_button_);
  buttons->addWidget(install_button_);
  buttons->addWidget(restart_button_);
  buttons->addWidget(close_button_);
  layout->addLayout(buttons);
  // Spare vertical space collects below the buttons, never between the
  // heading, the body text, and the buttons.
  layout->addStretch(0);

  connect(privacy_button_, &QPushButton::clicked, this, [this]() {
    emit open_privacy_preferences_requested();
  });
  connect(open_folder_button_, &QPushButton::clicked, this, [this]() { open_download_folder(); });
  connect(open_release_button_, &QPushButton::clicked, this, [this]() { open_release_page(); });
  connect(skip_button_, &QPushButton::clicked, this, [this]() { skip_current_version(); });
  connect(retry_button_, &QPushButton::clicked, this, [this]() {
    if (retry_install_on_error_ && latest_release_) {
      start_download_and_verify();
    } else {
      start_check();
    }
  });
  connect(install_button_, &QPushButton::clicked, this,
          [this]() { start_download_and_verify(); });
  connect(restart_button_, &QPushButton::clicked, this, [this]() { restart_now(); });
  connect(close_button_, &QPushButton::clicked, this, [this]() {
    if (stage_ == UpdateStage::Checking || stage_ == UpdateStage::Downloading) {
      cancel_active();
      return;
    }
    if (stage_ == UpdateStage::Installing) {
      return;  // never orphan an in-flight pkexec/apt transaction
    }
    accept();
  });

  if (!policy_.network.allows(NetworkFeature::AppUpdateCheck)) {
    show_offline_state();
  } else {
    heading_label_->setText(
        tr("<h3>RetireTier %1</h3>").arg(current_version_.toHtmlEscaped()));
    status_label_->setText(tr("Ready to check GitHub for signed RetireTier releases."));
    set_stage(UpdateStage::Idle);
  }
}

UpdateDialog::~UpdateDialog() {
  alive_ = false;
  stop_mac_thread();
  if (transport_) transport_->cancel();
  if (installer_process_) {
    installer_process_->disconnect(this);
    if (installer_process_->state() != QProcess::NotRunning) {
      installer_process_->kill();
      installer_process_->waitForFinished(1000);
    }
  }
}

void UpdateDialog::set_privacy_policy(const PrivacyPolicy& policy) {
  policy_ = policy;
  if (!policy_.network.allows(NetworkFeature::AppUpdateCheck)) {
    show_offline_state();
  }
}

void UpdateDialog::set_restart_callbacks(std::function<bool()> has_unsaved_changes,
                                         std::function<bool()> close_for_restart,
                                         std::function<QStringList()> restart_arguments) {
  has_unsaved_changes_ = std::move(has_unsaved_changes);
  close_for_restart_ = std::move(close_for_restart);
  restart_arguments_ = std::move(restart_arguments);
}

void UpdateDialog::set_installer_for_test(const QString& program, const QStringList& args) {
  test_installer_program_ = program;
  test_installer_args_ = args;
}

void UpdateDialog::set_running_binary_for_test(const QString& path) {
  running_binary_override_ = path;
}

void UpdateDialog::set_restart_handler_for_test(std::function<void()> fn) {
  test_restart_handler_ = std::move(fn);
}

void UpdateDialog::set_open_file_handler_for_test(std::function<bool(const QString&)> fn) {
  test_open_file_handler_ = std::move(fn);
}

QString UpdateDialog::status_text() const { return status_label_->text(); }

bool UpdateDialog::is_macos_mode() const {
  if (macos_mode_override_.has_value()) return *macos_mode_override_;
#ifdef Q_OS_MACOS
  return true;
#else
  return false;
#endif
}

void UpdateDialog::set_stage(UpdateStage stage) {
  if (stage_ != stage) {
    stage_ = stage;
    emit stage_changed(stage);
  }
  // Every stage change shows or hides widgets; refit once the caller has
  // finished updating them so compact states (up to date, checking, error,
  // offline) shrink to their content instead of keeping the tall
  // release-notes size.
  QTimer::singleShot(0, this, [this]() { fit_to_content(); });
}

void UpdateDialog::fit_to_content() {
  if (!layout()) return;
  layout()->activate();
  if (notes_view_ && !notes_view_->isHidden()) {
    // Update available: keep room for the release notes.
    setMinimumHeight(0);
    if (height() < 440) resize(std::max(width(), 600), 440);
    return;
  }
  // Hidden widgets (release notes, progress bar, install note) can leave the
  // cached size hint too tall, so use the layout's minimum height, which
  // counts only the widgets that are shown.
  const int h = std::max(minimumSizeHint().height(), layout()->minimumSize().height());
  if (h > 0) resize(width(), h);
}

void UpdateDialog::show_offline_state() {
  busy_ = false;
  set_stage(UpdateStage::Offline);
  setWindowTitle(tr("Check for Updates"));
  heading_label_->setText(tr("<h3>Update checks are disabled</h3>"));
  subheading_label_->hide();
  notes_view_->hide();
  progress_bar_->hide();
  install_note_label_->hide();

  status_label_->setText(
      tr("Update checks are turned off, so RetireTier does not contact the network.\n\n"
         "To check GitHub for signed releases, enable \"Allow app update checks\" in Privacy "
         "Preferences. Your plan data is never sent."));

  privacy_button_->show();
  open_folder_button_->hide();
  open_release_button_->hide();
  skip_button_->hide();
  retry_button_->hide();
  install_button_->hide();
  restart_button_->hide();
  close_button_->setText(tr("Close"));
  close_button_->setEnabled(true);
  close_button_->setDefault(true);
}

void UpdateDialog::show_offer_state() {
  if (!latest_release_) return;
  busy_ = false;
  set_stage(UpdateStage::Offering);
  setWindowTitle(tr("Update Available"));

  const ReleaseInfo& rel = *latest_release_;
  const QString tag = QString::fromStdString(rel.tag_name);
  heading_label_->setText(
      tr("<h3>RetireTier %1 is available</h3>").arg(tag.toHtmlEscaped()));

  QString sub = tr("You have %1.").arg(current_version_.toHtmlEscaped());
  if (!rel.published_at.empty()) {
    const QDateTime dt =
        QDateTime::fromString(QString::fromStdString(rel.published_at), Qt::ISODate);
    if (dt.isValid()) {
      sub += tr(" Released %1.")
                 .arg(QLocale().toString(dt.toLocalTime().date(), QLocale::ShortFormat));
    }
  }
  if (rel.prerelease) {
    sub += tr(" <b>This is a pre-release.</b>");
  }
  if (skipped_version() == tag) {
    sub += tr(" <i>(Previously skipped)</i>");
  }
  if (is_trusted_release_page_url(rel.html_url)) {
    const QString url = QString::fromStdString(rel.html_url);
    sub += QStringLiteral(" <a href=\"%1\">%2</a>").arg(url.toHtmlEscaped(), tr("Release page"));
  }
  subheading_label_->setText(sub);
  subheading_label_->show();

  const QString notes = QString::fromStdString(rel.notes).trimmed();
  notes_view_->setMarkdown(notes.isEmpty() ? tr("*No release notes.*") : notes);
  notes_view_->show();

  progress_bar_->hide();

  const auto pkg = platform_asset(rel);
  const bool installable =
      pkg.has_value() && rel.checksum_asset().has_value() && rel.signature_asset().has_value();

  if (installable) {
    const QString pkg_name = QString::fromStdString(pkg->name);
    if (is_macos_mode()) {
      install_note_label_->setText(
          tr("<small>Install downloads %1 and the signed SHA256SUMS, checks the minisign "
             "signature and SHA-256, then opens the disk image so you can drag "
             "<tt>RetireTier.app</tt> to Applications.</small>")
              .arg(pkg_name.toHtmlEscaped()));
    } else {
      install_note_label_->setText(
          tr("<small>Install downloads %1 and the signed SHA256SUMS, checks the minisign "
             "signature and SHA-256, then runs <tt>pkexec apt install</tt> (you'll be asked "
             "for your password).</small>")
              .arg(pkg_name.toHtmlEscaped()));
    }
  } else {
    const QString expected = is_macos_mode()
                                 ? QStringLiteral("retiretier-%1-Darwin-arm64.dmg")
                                       .arg(QString::fromStdString(rel.version.to_string()))
                                 : QStringLiteral("retiretier-%1-Linux-amd64.deb")
                                       .arg(QString::fromStdString(rel.version.to_string()));
    install_note_label_->setText(
        tr("<small>This release has no %1 package with a signed SHA256SUMS file, so it can't "
           "be installed from here. Download it from the release page.</small>")
            .arg(expected.toHtmlEscaped()));
  }
  install_note_label_->show();

  privacy_button_->hide();
  open_folder_button_->hide();
  open_release_button_->hide();
  retry_button_->hide();
  restart_button_->hide();
  skip_button_->show();
  install_button_->show();
  install_button_->setEnabled(installable);
  close_button_->setText(tr("&Later"));
  close_button_->setEnabled(true);
  (installable ? install_button_ : close_button_)->setDefault(true);
}

void UpdateDialog::finish_with_error(const QString& message, bool allow_retry_install) {
  if (background_ && stage_ == UpdateStage::Checking) {
    background_ = false;
    busy_ = false;
    set_stage(UpdateStage::Idle);
    return;
  }
  busy_ = false;
  retry_install_on_error_ = allow_retry_install;
  set_stage(UpdateStage::Error);
  setWindowTitle(tr("Update Error"));
  heading_label_->setText(tr("<h3>Update could not be completed</h3>"));
  progress_bar_->hide();
  install_note_label_->hide();
  status_label_->setText(message);

  privacy_button_->hide();
  install_button_->hide();
  skip_button_->hide();
  restart_button_->hide();
  open_folder_button_->hide();
  open_release_button_->setVisible(latest_release_ &&
                                   is_trusted_release_page_url(latest_release_->html_url));
  retry_button_->show();
  close_button_->setText(tr("Close"));
  close_button_->setEnabled(true);
  close_button_->setDefault(true);
  emit install_finished(false, message);
}

void UpdateDialog::enter_fallback(const QString& why) {
  busy_ = false;
  retry_install_on_error_ = true;
  set_stage(UpdateStage::Error);
  setWindowTitle(tr("Update Not Installed"));
  heading_label_->setText(tr("<h3>Manual installation required</h3>"));
  progress_bar_->hide();
  install_note_label_->hide();

  QString text;
  if (is_macos_mode()) {
    text = tr("%1\n\nThe verified package is at:\n%2\n\n"
              "Open the .dmg and drag RetireTier.app to Applications.")
               .arg(why, verified_file_path_);
  } else {
    text = tr("%1\n\nThe verified package is at:\n%2\n\n"
              "Install it from a terminal with:\n  sudo apt install \"%2\"")
               .arg(why, verified_file_path_);
  }
  status_label_->setText(text);

  privacy_button_->hide();
  install_button_->hide();
  skip_button_->hide();
  restart_button_->hide();
  open_folder_button_->setVisible(!verified_file_path_.isEmpty());
  open_release_button_->setVisible(latest_release_ &&
                                   is_trusted_release_page_url(latest_release_->html_url));
  retry_button_->show();
  close_button_->setText(tr("Close"));
  close_button_->setEnabled(true);
  close_button_->setDefault(true);
  emit install_finished(false, text);
}

void UpdateDialog::cancel_active() {
  if (transport_) transport_->cancel();
  busy_ = false;
  if (stage_ == UpdateStage::Downloading && latest_release_) {
    show_offer_state();
    status_label_->setText(tr("Download cancelled."));
    emit install_finished(false, tr("Download cancelled."));
    return;
  }
  set_stage(UpdateStage::Idle);
  reject();
}


void UpdateDialog::start_background_check() {
  if (!policy_.network.allows(NetworkFeature::AppUpdateCheck)) return;
  if (!transport_) return;
  background_ = true;
  latest_release_.reset();
  busy_ = true;
  set_stage(UpdateStage::Checking);
  const QUrl url(QString::fromLatin1(kDefaultReleaseApiUrl));
  QPointer<UpdateDialog> guard(this);
  transport_->get(url, kMetadataTimeoutMs, [guard](UpdateFetchResult res) {
    if (!guard || !guard->alive_) return;
    if (guard->stage_ != UpdateStage::Checking) return;
    guard->handle_release_json(res);
  });
}

void UpdateDialog::start_check() {
  background_ = false;
  if (!policy_.network.allows(NetworkFeature::AppUpdateCheck)) {
    show_offline_state();
    return;
  }
  if (!transport_) {
    finish_with_error(tr("Update transport is unavailable."));
    return;
  }

  latest_release_.reset();
  verified_file_path_.clear();
  verified_sha256_.clear();
  verified_key_id_.clear();
  verified_trusted_comment_.clear();
  retry_install_on_error_ = false;

  busy_ = true;
  set_stage(UpdateStage::Checking);
  setWindowTitle(tr("Check for Updates"));
  heading_label_->setText(tr("<h3>Checking for updates\u2026</h3>"));
  subheading_label_->hide();
  notes_view_->hide();
  install_note_label_->hide();
  status_label_->setText(tr("Checking GitHub for the latest RetireTier release\u2026"));

  progress_bar_->setRange(0, 0);
  progress_bar_->setFormat(tr("Checking\u2026"));
  progress_bar_->show();

  privacy_button_->hide();
  open_folder_button_->hide();
  open_release_button_->hide();
  skip_button_->hide();
  retry_button_->hide();
  install_button_->hide();
  restart_button_->hide();
  close_button_->setText(tr("Cancel"));
  close_button_->setEnabled(true);

  const QUrl url(QString::fromLatin1(kDefaultReleaseApiUrl));
  QPointer<UpdateDialog> guard(this);
  transport_->get(url, kMetadataTimeoutMs, [guard](UpdateFetchResult res) {
    if (!guard || !guard->alive_) return;
    if (guard->stage_ != UpdateStage::Checking) return;
    guard->handle_release_json(res);
  });
}

void UpdateDialog::handle_release_json(const UpdateFetchResult& res) {
  if (!res.ok) {
    finish_with_error(tr("Could not check for updates: %1").arg(res.error));
    return;
  }

  const ReleaseParseResult parsed = parse_github_release_json(
      std::string_view(res.body.constData(), static_cast<std::size_t>(res.body.size())));
  if (!parsed.ok()) {
    finish_with_error(
        tr("Invalid release metadata: %1").arg(QString::fromStdString(parsed.error)));
    return;
  }

  const ReleaseInfo& rel = *parsed.release;
  const std::string offered = rel.version.to_string();
  const std::string running = current_version_.toStdString();

  if (!is_newer_version(offered, running)) {
    if (background_) {
      background_ = false;
      busy_ = false;
      set_stage(UpdateStage::Idle);
      return;
    }
    busy_ = false;
    set_stage(UpdateStage::UpToDate);
    setWindowTitle(tr("Check for Updates"));
    heading_label_->setText(tr("<h3>RetireTier is up to date</h3>"));
    subheading_label_->hide();
    notes_view_->hide();
    progress_bar_->hide();
    install_note_label_->hide();

    if (is_newer_version(running, offered)) {
      status_label_->setText(
          tr("You're running RetireTier %1, newer than the latest release (%2) \u2014 you are up to date.")
              .arg(current_version_, QString::fromStdString(rel.tag_name)));
    } else {
      status_label_->setText(
          tr("You're running the latest version of RetireTier (%1) \u2014 you are up to date.")
              .arg(current_version_));
    }

    privacy_button_->hide();
    open_folder_button_->hide();
    open_release_button_->hide();
    skip_button_->hide();
    retry_button_->hide();
    install_button_->hide();
    restart_button_->hide();
    close_button_->setText(tr("Close"));
    close_button_->setEnabled(true);
    close_button_->setDefault(true);
    return;
  }

  latest_release_ = rel;
  if (background_) {
    background_ = false;
    const QString tag = QString::fromStdString(rel.tag_name);
    if (skipped_version() == tag) {
      busy_ = false;
      set_stage(UpdateStage::Idle);
      return;
    }
  }
  status_label_->setText(
      tr("Update available: RetireTier %1 (you have %2).")
          .arg(QString::fromStdString(rel.tag_name), current_version_));
  show_offer_state();
  if (!isVisible() && stage_ == UpdateStage::Offering) show();
}

std::optional<ReleaseAsset> UpdateDialog::platform_asset(const ReleaseInfo& info) const {
  if (is_macos_mode()) {
    return info.dmg_asset();
  }
#if defined(__aarch64__) || defined(_M_ARM64)
  return info.deb_asset("arm64");
#else
  return info.deb_asset("amd64");
#endif
}

void UpdateDialog::start_download_and_verify() {
  if (!policy_.network.allows(NetworkFeature::AppUpdateCheck)) {
    show_offline_state();
    return;
  }
  if (!latest_release_) {
    finish_with_error(tr("No update release is selected."));
    return;
  }
  if (update_signing_public_key().empty()) {
    finish_with_error(
        tr("The embedded release signing public key is not configured in this build. "
           "Refusing to download or verify updates."));
    return;
  }

  const auto sums_asset = latest_release_->checksum_asset();
  const auto sig_asset = latest_release_->signature_asset();
  const auto pkg_asset = platform_asset(*latest_release_);
  if (!sums_asset || !sig_asset || !pkg_asset) {
    finish_with_error(
        tr("Release %1 is missing SHA256SUMS, SHA256SUMS.minisig, or a package for this platform.")
            .arg(QString::fromStdString(latest_release_->tag_name)));
    return;
  }

  busy_ = true;
  set_stage(UpdateStage::Downloading);
  setWindowTitle(tr("Updating RetireTier"));
  heading_label_->setText(
      tr("<h3>Downloading RetireTier %1\u2026</h3>")
          .arg(QString::fromStdString(latest_release_->tag_name).toHtmlEscaped()));
  install_note_label_->hide();
  status_label_->setText(tr("Downloading SHA256SUMS\u2026"));

  progress_bar_->setRange(0, 0);
  progress_bar_->setFormat(tr("Downloading SHA256SUMS\u2026"));
  progress_bar_->show();

  privacy_button_->hide();
  open_folder_button_->hide();
  open_release_button_->hide();
  skip_button_->hide();
  retry_button_->hide();
  install_button_->hide();
  restart_button_->hide();
  close_button_->setText(tr("Cancel"));
  close_button_->setEnabled(true);

  QPointer<UpdateDialog> guard(this);
  transport_->get(QUrl(QString::fromStdString(sums_asset->download_url)), kMetadataTimeoutMs,
                  [guard](UpdateFetchResult res) {
                    if (!guard || !guard->alive_) return;
                    if (guard->stage_ != UpdateStage::Downloading) return;
                    if (!res.ok) {
                      guard->finish_with_error(
                          tr("Failed to download SHA256SUMS: %1").arg(res.error), true);
                      return;
                    }
                    guard->fetch_signature_and_verify(res.body);
                  });
}

void UpdateDialog::fetch_signature_and_verify(const QByteArray& sums_bytes) {
  const auto sig_asset = latest_release_->signature_asset();
  status_label_->setText(tr("Downloading SHA256SUMS.minisig\u2026"));
  progress_bar_->setRange(0, 0);
  progress_bar_->setFormat(tr("Verifying signature\u2026"));

  QPointer<UpdateDialog> guard(this);
  transport_->get(QUrl(QString::fromStdString(sig_asset->download_url)), kMetadataTimeoutMs,
                  [guard, sums_bytes](UpdateFetchResult res) {
                    if (!guard || !guard->alive_) return;
                    if (guard->stage_ != UpdateStage::Downloading) return;
                    if (!res.ok) {
                      guard->finish_with_error(
                          tr("Failed to download SHA256SUMS.minisig: %1").arg(res.error), true);
                      return;
                    }

                    const std::string_view sums_sv(sums_bytes.constData(),
                                                   static_cast<std::size_t>(sums_bytes.size()));
                    const std::string_view sig_sv(res.body.constData(),
                                                  static_cast<std::size_t>(res.body.size()));
                    const MinisignResult sig =
                        verify_minisign_signature(sums_sv, sig_sv, update_signing_public_key());
                    if (!sig.ok) {
                      guard->finish_with_error(
                          tr("Signature verification failed: %1").arg(QString::fromStdString(sig.error)));
                      return;
                    }

                    const auto pkg = guard->platform_asset(*guard->latest_release_);
                    if (!pkg) {
                      guard->finish_with_error(tr("No compatible package asset for this platform."));
                      return;
                    }
                    const ReleaseBindingResult binding = verify_release_binding(
                        sig.trusted_comment, sums_sv, pkg->name,
                        guard->latest_release_->version.to_string(),
                        guard->current_version_.toStdString());
                    if (!binding.ok) {
                      guard->finish_with_error(
                          tr("Update refused: %1").arg(QString::fromStdString(binding.message)));
                      return;
                    }

                    guard->download_package(sums_bytes, sig);
                  });
}

void UpdateDialog::download_package(const QByteArray& sums_bytes, const MinisignResult& sig_info) {
  const auto pkg_asset = platform_asset(*latest_release_);
  const QString pkg_qname = QString::fromStdString(pkg_asset->name);
  status_label_->setText(tr("Signature verified (key %1). Downloading %2\u2026")
                             .arg(QString::fromStdString(sig_info.key_id_hex), pkg_qname));
  progress_bar_->setRange(0, 0);
  progress_bar_->setFormat(tr("Downloading %1\u2026").arg(pkg_qname));

  QPointer<UpdateDialog> guard(this);
  const std::string pkg_name = pkg_asset->name;
  const qint64 asset_size = static_cast<qint64>(pkg_asset->size);

  UpdateProgressCallback on_progress = [guard, pkg_qname, asset_size](qint64 received,
                                                                      qint64 total) {
    if (!guard || !guard->alive_ || guard->stage_ != UpdateStage::Downloading) return;
    const qint64 effective_total = (total > 0) ? total : asset_size;
    if (effective_total > 0) {
      guard->progress_bar_->setRange(0, 1000);
      const qint64 clamped = std::clamp<qint64>(received, 0, effective_total);
      const int scaled = static_cast<int>((clamped * 1000) / effective_total);
      guard->progress_bar_->setValue(scaled);
      guard->progress_bar_->setFormat(QStringLiteral("%p%"));
    } else {
      guard->progress_bar_->setRange(0, 0);
      guard->progress_bar_->setFormat(tr("Downloading\u2026"));
    }
    guard->status_label_->setText(
        tr("Downloading %1\u2026 %2")
            .arg(pkg_qname, format_download_progress(received, effective_total)));
  };

  transport_->get_with_progress(
      QUrl(QString::fromStdString(pkg_asset->download_url)), kDownloadInactivityTimeoutMs,
      std::move(on_progress),
      [guard, sums_bytes, sig_info, pkg_name](UpdateFetchResult res) {
        if (!guard || !guard->alive_) return;
        if (guard->stage_ != UpdateStage::Downloading) return;
        if (!res.ok) {
          guard->finish_with_error(tr("Package download failed: %1").arg(res.error), true);
          return;
        }

        QDir().mkpath(guard->download_dir_);
        const QString safe_name = QFileInfo(QString::fromStdString(pkg_name)).fileName();
        const QString dest_path = QDir(guard->download_dir_).filePath(safe_name);
        const QString part_path = dest_path + QStringLiteral(".part");

        QFile out(part_path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
          guard->finish_with_error(tr("Could not write package to %1.").arg(dest_path), true);
          return;
        }
        if (out.write(res.body) != res.body.size() || !out.flush()) {
          out.close();
          QFile::remove(part_path);
          guard->finish_with_error(tr("Incomplete write while saving package to %1.").arg(dest_path),
                                   true);
          return;
        }
        out.close();

        const std::string_view sums_sv(sums_bytes.constData(),
                                       static_cast<std::size_t>(sums_bytes.size()));
        const ChecksumResult chk = verify_file_sha256(
            std::filesystem::path(QFile::encodeName(part_path).constData()), sums_sv, pkg_name);
        if (!chk.ok()) {
          QFile::remove(part_path);
          guard->finish_with_error(
              tr("Checksum verification failed \u2014 unverified file deleted: %1")
                  .arg(QString::fromStdString(chk.message)));
          return;
        }

        QFile::remove(dest_path);
        if (!QFile::rename(part_path, dest_path)) {
          QFile::remove(part_path);
          guard->finish_with_error(tr("Could not move verified package to %1.").arg(dest_path),
                                   true);
          return;
        }

        guard->verified_file_path_ = QFileInfo(dest_path).absoluteFilePath();
        guard->verified_sha256_ = QString::fromStdString(chk.actual);
        guard->verified_key_id_ = QString::fromStdString(sig_info.key_id_hex);
        guard->verified_trusted_comment_ = QString::fromStdString(sig_info.trusted_comment);

        if (!guard->auto_install_) {
          guard->busy_ = false;
          guard->set_stage(UpdateStage::Done);
          guard->progress_bar_->hide();
          guard->close_button_->setText(tr("Close"));
          guard->open_folder_button_->show();
          guard->status_label_->setText(
              tr("Verified download ready:\n%1\n\nMinisign key: %2 (%3)\nSHA-256: %4")
                  .arg(guard->verified_file_path_, guard->verified_key_id_,
                       guard->verified_trusted_comment_, guard->verified_sha256_));
          emit guard->install_finished(true, guard->status_label_->text());
          return;
        }

        guard->run_installer();
      });
}

void UpdateDialog::run_installer() {
  const QString pkg_name = QFileInfo(verified_file_path_).fileName();
  const QString tag =
      latest_release_ ? QString::fromStdString(latest_release_->tag_name) : QString();

  if (is_macos_mode() && (test_installer_program_.isEmpty() || mac_installer_for_test_)) {
    install_dir_ = std::make_unique<QTemporaryDir>(
        QDir::tempPath() + QStringLiteral("/retiretier-install-XXXXXX"));
    QString stage_error;
    const QString staged =
        stage_verified_package(verified_file_path_, verified_sha256_, *install_dir_, &stage_error);
    if (staged.isEmpty()) {
      install_dir_.reset();
      finish_with_error(stage_error);
      return;
    }
    run_mac_installer(staged);
    return;
  }

  // Linux .deb install (or test installer override): stage a private copy and
  // re-verify SHA-256 right before handing it to pkexec and the install helper,
  // which copies it out of the user's reach and checks it once more as root.
  install_dir_ =
      std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/retiretier-install-XXXXXX"));
  QString stage_error;
  const QString staged =
      stage_verified_package(verified_file_path_, verified_sha256_, *install_dir_, &stage_error);
  if (staged.isEmpty()) {
    install_dir_.reset();
    finish_with_error(stage_error);
    return;
  }

  QString program;
  QStringList args;
  if (!test_installer_program_.isEmpty()) {
    program = test_installer_program_;
    args = test_installer_args_;
    args << staged;
  } else {
    const QString running_bin = running_binary_override_.isEmpty()
                                    ? QCoreApplication::applicationFilePath()
                                    : running_binary_override_;
    if (running_bin != kInstalledBinary) {
      install_dir_.reset();
      enter_fallback(
          tr("This RetireTier (%1) wasn't installed from the .deb, so the package can't be "
             "installed in its place automatically.")
              .arg(running_bin));
      return;
    }
    const QStringList cmd = linux_install_command(staged, verified_sha256_);
    if (!QFileInfo(cmd.at(0)).isExecutable() || !QFileInfo(cmd.at(1)).isExecutable()) {
      install_dir_.reset();
      enter_fallback(tr("pkexec or RetireTier's install helper isn't available, so the package "
                        "can't be installed from here."));
      return;
    }
    program = cmd.at(0);
    args = cmd.mid(1);
  }

  busy_ = true;
  set_stage(UpdateStage::Installing);
  setWindowTitle(tr("Updating RetireTier"));
  heading_label_->setText(
      tr("<h3>Installing RetireTier %1\u2026</h3>").arg(tag.toHtmlEscaped()));
  status_label_->setText(
      tr("Installing %1\u2026\nEnter your password in the system prompt.").arg(pkg_name));
  progress_bar_->setRange(0, 0);
  progress_bar_->setFormat(tr("Installing\u2026"));
  progress_bar_->show();

  privacy_button_->hide();
  open_folder_button_->hide();
  open_release_button_->hide();
  skip_button_->hide();
  retry_button_->hide();
  install_button_->hide();
  restart_button_->hide();
  close_button_->setText(tr("Close"));
  close_button_->setEnabled(false);

  installer_process_ = new QProcess(this);
  installer_process_->setWorkingDirectory(install_dir_->path());
  installer_process_->setProcessChannelMode(QProcess::MergedChannels);
  connect(installer_process_, &QProcess::finished, this,
          [this](int code, QProcess::ExitStatus st) {
            on_installer_finished(code, st == QProcess::CrashExit);
          });
  connect(installer_process_, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError err) {
            if (err == QProcess::FailedToStart) {
              on_installer_finished(127, false);
            }
          });
  installer_process_->start(program, args);  // argv list, never a shell
}


void UpdateDialog::set_mac_installer_for_test(bool enabled, const QString& bundle,
                                              macupdate::Runner runner) {
  mac_installer_for_test_ = enabled;
  mac_bundle_for_test_ = bundle;
  mac_runner_for_test_ = std::move(runner);
}

void UpdateDialog::stop_mac_thread() {
  if (!mac_thread_) return;
  if (mac_control_) mac_control_->canceled.store(true);
  mac_thread_->wait(15000);
}

void UpdateDialog::open_mac_disk_image(const QString& why) {
  const QString tag =
      latest_release_ ? QString::fromStdString(latest_release_->tag_name) : QString();
  const bool opened = test_open_file_handler_
                          ? test_open_file_handler_(verified_file_path_)
                          : QDesktopServices::openUrl(QUrl::fromLocalFile(verified_file_path_));
  busy_ = false;
  set_stage(UpdateStage::Done);
  setWindowTitle(tr("Update Ready"));
  heading_label_->setText(tr("<h3>RetireTier %1 is ready to install</h3>").arg(tag.toHtmlEscaped()));
  progress_bar_->hide();
  install_note_label_->hide();
  QString text;
  if (!why.isEmpty()) {
    text = tr("RetireTier couldn't replace itself: %1\n\n").arg(why);
  }
  if (!opened) {
    text += tr("Couldn't open %1. Open it from Finder and drag RetireTier.app to Applications.")
                .arg(verified_file_path_);
  } else {
    text += tr("RetireTier %1 was downloaded and verified (key %2).\n\n"
               "The disk image is open — drag RetireTier.app to Applications, then quit and "
               "reopen RetireTier.")
                .arg(tag, verified_key_id_);
  }
  status_label_->setText(text);
  privacy_button_->hide();
  install_button_->hide();
  skip_button_->hide();
  retry_button_->hide();
  restart_button_->hide();
  open_folder_button_->show();
  open_release_button_->hide();
  close_button_->setText(tr("Close"));
  close_button_->setEnabled(true);
  close_button_->setDefault(true);
}

void UpdateDialog::run_mac_installer(const QString& staged) {
  const QString bundle = mac_installer_for_test_
                             ? mac_bundle_for_test_
                             : macupdate::bundleOf(QCoreApplication::applicationFilePath());
  if (const QString why = macupdate::whyNot(bundle); !why.isEmpty()) {
    open_mac_disk_image(why);
    return;
  }

  macupdate::Request request;
  request.dmg = staged;
  request.sha256 = verified_sha256_;
  request.bundle = bundle;
  request.releaseVersion =
      latest_release_ ? QString::fromStdString(latest_release_->version.to_string()) : QString();
  request.currentVersion = current_version_;
  request.tempRoot = QDir::tempPath();
  request.systemVersion = QSysInfo::productVersion();

  busy_ = true;
  set_stage(UpdateStage::Installing);
  setWindowTitle(tr("Updating RetireTier"));
  const QString tag =
      latest_release_ ? QString::fromStdString(latest_release_->tag_name) : QString();
  heading_label_->setText(tr("<h3>Installing RetireTier %1…</h3>").arg(tag.toHtmlEscaped()));
  status_label_->setText(tr("Installing %1…").arg(QFileInfo(verified_file_path_).fileName()));
  progress_bar_->setRange(0, 0);
  progress_bar_->show();
  close_button_->setEnabled(false);

  struct Job {
    macupdate::Result result;
  };
  auto job = std::make_shared<Job>();
  mac_control_ = std::make_shared<macupdate::Control>();
  const auto control = mac_control_;
  const macupdate::Runner runner =
      mac_installer_for_test_ ? mac_runner_for_test_ : macupdate::Runner();
  QThread* thread = QThread::create([job, request, runner, control] {
    try {
      job->result = macupdate::install(request, runner, {}, control);
    } catch (const std::exception& e) {
      job->result.error = QString::fromLocal8Bit(e.what());
    } catch (...) {
      job->result.error = QStringLiteral("The update stopped unexpectedly.");
    }
  });
  mac_thread_ = thread;
  connect(thread, &QThread::finished, this, [this, thread, job, bundle] {
    thread->wait();
    if (mac_thread_ == thread) mac_thread_ = nullptr;
    thread->deleteLater();
    mac_control_.reset();
    if (!alive_) return;
    if (job->result.installed) mac_updated_bundle_ = bundle;
    finish_mac_install(job->result);
  });
  thread->start();
}

void UpdateDialog::finish_mac_install(const macupdate::Result& result) {
  if (result.packageChanged) {
    install_dir_.reset();
    finish_with_error(result.error + tr(" Nothing was installed."));
    return;
  }
  if (!result.installed) {
    open_mac_disk_image(result.error);
    return;
  }
  install_dir_.reset();
  busy_ = false;
  set_stage(UpdateStage::RestartReady);
  setWindowTitle(tr("Restart RetireTier"));
  const QString tag =
      latest_release_ ? QString::fromStdString(latest_release_->tag_name) : QString();
  heading_label_->setText(tr("<h3>RetireTier %1 was installed</h3>").arg(tag.toHtmlEscaped()));
  progress_bar_->hide();
  const bool unsaved = has_unsaved_changes_ && has_unsaved_changes_();
  QString text = tr("RetireTier %1 was installed. Restart RetireTier now to use it?").arg(tag);
  if (unsaved) {
    text += tr("\n\nThe open plan has unsaved changes. You will be asked whether to save them "
               "before RetireTier closes.");
  }
  status_label_->setText(text);
  privacy_button_->hide();
  open_folder_button_->hide();
  open_release_button_->hide();
  skip_button_->hide();
  retry_button_->hide();
  install_button_->hide();
  restart_button_->show();
  close_button_->setText(tr("&Later"));
  close_button_->setEnabled(true);
  (unsaved ? close_button_ : restart_button_)->setDefault(true);
  emit install_finished(true, tr("RetireTier %1 was installed.").arg(tag));
}

void UpdateDialog::on_installer_finished(int exit_code, bool crashed) {
  if (!installer_process_) return;
  const QString output = QString::fromLocal8Bit(installer_process_->readAll()).trimmed();
  installer_process_->deleteLater();
  installer_process_ = nullptr;
  install_dir_.reset();

  if (crashed || exit_code != 0) {
    QString why;
    if (exit_code == 126) {
      why = tr("The password prompt was dismissed, so nothing was installed.");
    } else if (exit_code == 127) {
      why = tr("Not authorized to install packages (pkexec exit 127).");
    } else {
      why = tr("apt couldn't install the package (exit %1).").arg(exit_code);
      if (!output.isEmpty()) {
        why += QLatin1Char('\n') + output.right(600);
      }
    }
    enter_fallback(why);
    return;
  }

  busy_ = false;
  set_stage(UpdateStage::RestartReady);
  setWindowTitle(tr("Restart RetireTier"));

  const QString tag =
      latest_release_ ? QString::fromStdString(latest_release_->tag_name) : QString();
  const bool unsaved = has_unsaved_changes_ && has_unsaved_changes_();

  heading_label_->setText(
      tr("<h3>RetireTier %1 was installed</h3>").arg(tag.toHtmlEscaped()));
  progress_bar_->hide();
  install_note_label_->hide();

  QString text = tr("RetireTier %1 was installed. Restart RetireTier now to use it?").arg(tag);
  if (unsaved) {
    text += tr("\n\nThe open plan has unsaved changes. You will be asked whether to save them "
               "before RetireTier closes.");
  }
  status_label_->setText(text);

  privacy_button_->hide();
  open_folder_button_->hide();
  open_release_button_->hide();
  skip_button_->hide();
  retry_button_->hide();
  install_button_->hide();
  restart_button_->show();
  close_button_->setText(tr("&Later"));
  close_button_->setEnabled(true);
  (unsaved ? close_button_ : restart_button_)->setDefault(true);

  emit install_finished(true, tr("RetireTier %1 was installed.").arg(tag));
}

void UpdateDialog::restart_now() {
  if (stage_ != UpdateStage::RestartReady) return;
  // Close the main window first so unsaved-changes prompts run normally;
  // cancelling there keeps RetireTier running.
  if (close_for_restart_ && !close_for_restart_()) {
    return;
  }
  if (test_restart_handler_) {
    test_restart_handler_();
    accept();
    return;
  }
  const QStringList args = restart_arguments_ ? restart_arguments_() : QStringList();
  if (!mac_updated_bundle_.isEmpty()) {
    const QString bundle = mac_updated_bundle_;
    const macupdate::Output launched =
        macupdate::runCommand(macupdate::restartCommand(bundle, args));
    if (!launched.ok) {
      QString rollback_error;
      const bool restored = macupdate::rollback(bundle, &rollback_error);
      if (restored) {
        mac_updated_bundle_.clear();
        macupdate::runCommand(macupdate::restartCommand(bundle, args));
        finish_with_error(tr("RetireTier was updated, but the new version couldn't be started. The previous version was restored."));
      } else {
        finish_with_error(tr("RetireTier was updated, but the new version couldn't be started. %1").arg(rollback_error));
      }
      return;
    }
    accept();
    QCoreApplication::exit(0);
    return;
  }
  QProcess::startDetached(kInstalledBinary, args);
  accept();
  QCoreApplication::exit(0);
}

void UpdateDialog::open_download_folder() {
  QDesktopServices::openUrl(QUrl::fromLocalFile(download_dir_));
}

void UpdateDialog::open_release_page() {
  if (latest_release_ && is_trusted_release_page_url(latest_release_->html_url)) {
    QDesktopServices::openUrl(QUrl(QString::fromStdString(latest_release_->html_url)));
  }
}

void UpdateDialog::skip_current_version() {
  if (latest_release_) {
    set_skipped_version(QString::fromStdString(latest_release_->tag_name));
  }
  set_stage(UpdateStage::Idle);
  reject();
}

}  // namespace retiretier::app
