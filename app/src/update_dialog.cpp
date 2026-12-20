#include "update_dialog.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include "retiretier/version.hpp"

namespace retiretier::app {

namespace {

constexpr int kMetadataTimeoutMs = 30000;
constexpr int kDownloadTimeoutMs = 120000;
constexpr int kMaxRedirects = 5;

class QtNetworkUpdateTransport final : public QObject, public UpdateTransport {
 public:
  explicit QtNetworkUpdateTransport(QObject* parent = nullptr)
      : QObject(parent), nam_(new QNetworkAccessManager(this)) {}

  void get(const QUrl& url, int timeout_ms, std::function<void(UpdateFetchResult)> done) override {
    cancel();
    fetch_with_redirects(url, timeout_ms, 0, std::move(done));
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

    connect(reply, &QNetworkReply::finished, this,
            [this, reply, timeout_ms, redirects, done = std::move(done)]() mutable {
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
                fetch_with_redirects(next, timeout_ms, redirects + 1, std::move(done));
                return;
              }

              UpdateFetchResult result;
              const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
              if (timed_out_) {
                result.ok = false;
                result.error = tr("Update request timed out.");
              } else if (reply->error() != QNetworkReply::NoError) {
                result.ok = false;
                result.error = reply->errorString();
              } else if (status < 200 || status >= 300) {
                result.ok = false;
                result.error = tr("Unexpected HTTP status %1.").arg(status);
              } else {
                result.ok = true;
                result.body = reply->readAll();
              }
              reply->deleteLater();
              done(std::move(result));
            });
  }

  QNetworkAccessManager* nam_ = nullptr;
  QPointer<QNetworkReply> active_reply_;
  QPointer<QTimer> timeout_timer_;
  bool timed_out_ = false;
};

QString default_download_dir() {
  QString base = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
  if (base.isEmpty()) base = QDir::tempPath();
  return QDir(base).filePath(QStringLiteral("RetireTier-updates"));
}

QString format_size_bytes(std::int64_t bytes) {
  if (bytes <= 0) return QStringLiteral("unknown size");
  const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  if (mb >= 1.0) return QString::number(mb, 'f', 1) + QStringLiteral(" MiB");
  const double kb = static_cast<double>(bytes) / 1024.0;
  return QString::number(kb, 'f', 0) + QStringLiteral(" KiB");
}

}  // namespace

std::shared_ptr<UpdateTransport> make_qt_update_transport(QObject* parent) {
  return std::make_shared<QtNetworkUpdateTransport>(parent);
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
      download_dir_(download_dir.isEmpty() ? default_download_dir() : download_dir) {
  setWindowTitle(tr("Check for Updates"));
  setModal(true);
  setMinimumWidth(520);

  auto* layout = new QVBoxLayout(this);
  layout->setSpacing(10);

  status_label_ = new QLabel(this);
  status_label_->setObjectName(QStringLiteral("update_status_label"));
  status_label_->setWordWrap(true);
  QFont sf = status_label_->font();
  sf.setBold(true);
  status_label_->setFont(sf);
  layout->addWidget(status_label_);

  notes_view_ = new QPlainTextEdit(this);
  notes_view_->setObjectName(QStringLiteral("update_notes_view"));
  notes_view_->setReadOnly(true);
  notes_view_->setMinimumHeight(140);
  notes_view_->hide();
  layout->addWidget(notes_view_, 1);

  auto* buttons = new QHBoxLayout();
  privacy_button_ = new QPushButton(tr("Open Privacy Preferences…"), this);
  privacy_button_->setObjectName(QStringLiteral("update_privacy_button"));
  privacy_button_->hide();
  connect(privacy_button_, &QPushButton::clicked, this, [this]() {
    emit open_privacy_preferences_requested();
    accept();
  });
  buttons->addWidget(privacy_button_);

  download_button_ = new QPushButton(tr("Download && Verify"), this);
  download_button_->setObjectName(QStringLiteral("update_action_button"));
  download_button_->hide();
  connect(download_button_, &QPushButton::clicked, this, [this]() { start_download_and_verify(); });
  buttons->addWidget(download_button_);

  open_folder_button_ = new QPushButton(tr("Open Download Folder"), this);
  open_folder_button_->setObjectName(QStringLiteral("update_open_folder_button"));
  open_folder_button_->hide();
  connect(open_folder_button_, &QPushButton::clicked, this, [this]() { open_download_folder(); });
  buttons->addWidget(open_folder_button_);

  buttons->addStretch(1);

  close_button_ = new QPushButton(tr("Close"), this);
  connect(close_button_, &QPushButton::clicked, this, [this]() {
    if (transport_) transport_->cancel();
    reject();
  });
  buttons->addWidget(close_button_);
  layout->addLayout(buttons);

  if (!policy_.network.allows(NetworkFeature::AppUpdateCheck)) {
    show_offline_state();
  } else {
    status_label_->setText(tr("Ready to check for updates (current version: %1).").arg(current_version_));
  }
}

UpdateDialog::~UpdateDialog() {
  alive_ = false;
  if (transport_) transport_->cancel();
}

QString UpdateDialog::status_text() const {
  return status_label_ ? status_label_->text() : QString();
}

void UpdateDialog::show_offline_state() {
  busy_ = false;
  status_label_->setText(
      tr("RetireTier is offline by default — no network request was made.\n\n"
         "To check for signed releases, enable 'Allow app update checks' in Privacy Preferences."));
  notes_view_->hide();
  download_button_->hide();
  open_folder_button_->hide();
  privacy_button_->show();
}

void UpdateDialog::set_busy(bool busy, const QString& message) {
  busy_ = busy;
  status_label_->setText(message);
  download_button_->setEnabled(!busy);
  close_button_->setText(busy ? tr("Cancel") : tr("Close"));
}

void UpdateDialog::finish_with_error(const QString& message) {
  busy_ = false;
  status_label_->setText(message);
  download_button_->setEnabled(latest_release_.has_value());
  close_button_->setText(tr("Close"));
}

void UpdateDialog::start_check() {
  try {
    require_update_check_allowed(policy_);
  } catch (const NetworkDisabledError&) {
    show_offline_state();
    return;
  }

  if (!transport_) {
    finish_with_error(tr("Update transport is unavailable."));
    return;
  }

  latest_release_.reset();
  verified_file_path_.clear();
  notes_view_->hide();
  download_button_->hide();
  open_folder_button_->hide();
  privacy_button_->hide();

  set_busy(true, tr("Checking GitHub Releases for a newer version of RetireTier…"));
  QPointer<UpdateDialog> guard(this);
  transport_->get(QUrl(QString::fromLatin1(kDefaultReleaseApiUrl)), kMetadataTimeoutMs,
                  [guard](UpdateFetchResult res) {
                    if (!guard || !guard->alive_) return;
                    guard->handle_release_json(res);
                  });
}

void UpdateDialog::handle_release_json(const UpdateFetchResult& res) {
  if (!res.ok) {
    finish_with_error(tr("Could not check for updates: %1").arg(res.error));
    return;
  }

  const auto parsed = parse_github_release_json(std::string_view(res.body.constData(),
                                                                 static_cast<std::size_t>(res.body.size())));
  if (!parsed.ok()) {
    finish_with_error(tr("Could not parse release metadata: %1").arg(QString::fromStdString(parsed.error)));
    return;
  }

  const ReleaseInfo& info = *parsed.release;
  if (info.draft || info.prerelease || !is_newer_version(info.tag_name, current_version_.toStdString())) {
    busy_ = false;
    status_label_->setText(tr("RetireTier %1 is up to date (latest release: %2).")
                               .arg(current_version_, QString::fromStdString(info.tag_name)));
    close_button_->setText(tr("Close"));
    return;
  }

  latest_release_ = info;
  busy_ = false;
  close_button_->setText(tr("Close"));

  const auto asset = platform_asset(info);
  QString headline = tr("Update available: %1 → %2")
                         .arg(current_version_, QString::fromStdString(info.version.to_string()));
  if (asset) {
    headline += tr("\nPackage: %1 (%2)")
                    .arg(QString::fromStdString(asset->name), format_size_bytes(asset->size));
  } else {
    headline += tr("\nNo prebuilt package for this platform was found in this release.");
  }
  status_label_->setText(headline);

  if (!info.notes.empty()) {
    notes_view_->setPlainText(QString::fromStdString(info.notes));
    notes_view_->show();
  }
  if (asset) {
    download_button_->setEnabled(true);
    download_button_->show();
  }
}

std::optional<ReleaseAsset> UpdateDialog::platform_asset(const ReleaseInfo& info) const {
#ifdef Q_OS_MACOS
  return info.dmg_asset();
#else
#if defined(__aarch64__) || defined(_M_ARM64)
  if (auto arm = info.deb_asset("arm64")) return arm;
#endif
  return info.deb_asset("amd64");
#endif
}

void UpdateDialog::start_download_and_verify() {
  try {
    require_update_check_allowed(policy_);
  } catch (const NetworkDisabledError&) {
    show_offline_state();
    return;
  }

  if (!latest_release_) {
    finish_with_error(tr("No update release is loaded."));
    return;
  }

  if (update_signing_public_key().empty()) {
    finish_with_error(
        tr("Refusing to download update: the release minisign public key is not configured in this build. "
           "See docs/releasing.md to configure release signing."));
    return;
  }

  const auto sums_asset = latest_release_->checksum_asset();
  const auto sig_asset = latest_release_->signature_asset();
  const auto pkg_asset = platform_asset(*latest_release_);
  if (!sums_asset || !sig_asset || !pkg_asset) {
    finish_with_error(tr("Release is missing required signed assets (package, SHA256SUMS, or SHA256SUMS.minisig)."));
    return;
  }

  if (!is_allowed_update_url(sums_asset->download_url) ||
      !is_allowed_update_url(sig_asset->download_url) ||
      !is_allowed_update_url(pkg_asset->download_url)) {
    finish_with_error(tr("Blocked download: one or more release asset URLs are outside GitHub release hosts."));
    return;
  }

  set_busy(true, tr("Downloading SHA256SUMS…"));
  QPointer<UpdateDialog> guard(this);
  transport_->get(QUrl(QString::fromStdString(sums_asset->download_url)), kMetadataTimeoutMs,
                  [guard](UpdateFetchResult res) {
                    if (!guard || !guard->alive_) return;
                    if (!res.ok) {
                      guard->finish_with_error(tr("Could not download SHA256SUMS: %1").arg(res.error));
                      return;
                    }
                    guard->fetch_signature_and_verify(res.body);
                  });
}

void UpdateDialog::fetch_signature_and_verify(const QByteArray& sums_bytes) {
  const auto sig_asset = latest_release_->signature_asset();
  set_busy(true, tr("Downloading SHA256SUMS.minisig and verifying signature…"));
  QPointer<UpdateDialog> guard(this);
  transport_->get(QUrl(QString::fromStdString(sig_asset->download_url)), kMetadataTimeoutMs,
                  [guard, sums_bytes](UpdateFetchResult res) {
                    if (!guard || !guard->alive_) return;
                    if (!res.ok) {
                      guard->finish_with_error(tr("Could not download SHA256SUMS.minisig: %1").arg(res.error));
                      return;
                    }
                    const std::string_view sums_sv(sums_bytes.constData(),
                                                   static_cast<std::size_t>(sums_bytes.size()));
                    const std::string_view sig_sv(res.body.constData(),
                                                  static_cast<std::size_t>(res.body.size()));
                    const MinisignResult sig_res =
                        verify_minisign_signature(sums_sv, sig_sv, update_signing_public_key());
                    if (!sig_res.ok) {
                      guard->finish_with_error(
                          tr("Signature verification failed — download aborted: %1")
                              .arg(QString::fromStdString(sig_res.error)));
                      return;
                    }
                    // Bind the signed SHA256SUMS to the offered release: the signed
                    // trusted comment and the package name must name the offered
                    // version, which must be newer than the running version.
                    if (!guard->latest_release_) {
                      guard->finish_with_error(tr("No release information to verify against."));
                      return;
                    }
                    const auto offered_pkg = guard->platform_asset(*guard->latest_release_);
                    if (!offered_pkg) {
                      guard->finish_with_error(tr("Release is missing a package for this platform."));
                      return;
                    }
                    const ReleaseBindingResult binding = verify_release_binding(
                        sig_res.trusted_comment, sums_sv, offered_pkg->name,
                        guard->latest_release_->tag_name, guard->current_version_.toStdString());
                    if (!binding.ok) {
                      guard->finish_with_error(
                          tr("Update refused: signed release does not match the offered version: %1")
                              .arg(QString::fromStdString(binding.message)));
                      return;
                    }
                    guard->download_package(sums_bytes, sig_res);
                  });
}

void UpdateDialog::download_package(const QByteArray& sums_bytes, const MinisignResult& sig_info) {
  const auto pkg_asset = platform_asset(*latest_release_);
  set_busy(true, tr("Signature verified (key %1). Downloading %2…")
                     .arg(QString::fromStdString(sig_info.key_id_hex),
                          QString::fromStdString(pkg_asset->name)));

  QPointer<UpdateDialog> guard(this);
  transport_->get(QUrl(QString::fromStdString(pkg_asset->download_url)), kDownloadTimeoutMs,
                  [guard, sums_bytes, sig_info, pkg_name = pkg_asset->name](UpdateFetchResult res) {
                    if (!guard || !guard->alive_) return;
                    if (!res.ok) {
                      guard->finish_with_error(tr("Could not download package: %1").arg(res.error));
                      return;
                    }

                    QDir dir(guard->download_dir_);
                    if (!dir.mkpath(QStringLiteral("."))) {
                      guard->finish_with_error(tr("Could not create download directory: %1").arg(guard->download_dir_));
                      return;
                    }
                    const QString clean_name = QFileInfo(QString::fromStdString(pkg_name)).fileName();
                    const QString dest_path = dir.filePath(clean_name);

                    QFile out(dest_path);
                    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
                        out.write(res.body) != res.body.size() || !out.flush()) {
                      out.close();
                      QFile::remove(dest_path);
                      guard->finish_with_error(tr("Could not write downloaded package to %1").arg(dest_path));
                      return;
                    }
                    out.close();

                    const std::string_view sums_sv(sums_bytes.constData(),
                                                   static_cast<std::size_t>(sums_bytes.size()));
                    const ChecksumResult chk = verify_file_sha256(
                        std::filesystem::path(QFile::encodeName(dest_path).constData()), sums_sv, pkg_name);
                    if (!chk.ok()) {
                      QFile::remove(dest_path);
                      guard->finish_with_error(
                          tr("Checksum verification failed — unverified file deleted: %1")
                              .arg(QString::fromStdString(chk.message)));
                      return;
                    }

                    guard->verified_file_path_ = dest_path;
                    guard->busy_ = false;
                    guard->close_button_->setText(tr("Close"));
                    guard->download_button_->hide();
                    guard->open_folder_button_->show();

#ifdef Q_OS_MACOS
                    const QString install_hint =
                        tr("Open the .dmg and drag RetireTier.app to your Applications folder.");
#else
                    const QString install_hint =
                        tr("Install from a terminal with:\n  sudo apt install \"%1\"").arg(dest_path);
#endif
                    guard->status_label_->setText(
                        tr("Verified download ready:\n%1\n\nMinisign key: %2 (%3)\nSHA-256: %4\n\n%5")
                            .arg(dest_path,
                                 QString::fromStdString(sig_info.key_id_hex),
                                 QString::fromStdString(sig_info.trusted_comment),
                                 QString::fromStdString(chk.actual),
                                 install_hint));
                  });
}

void UpdateDialog::open_download_folder() {
  QDesktopServices::openUrl(QUrl::fromLocalFile(download_dir_));
}

}  // namespace retiretier::app
