#pragma once

#include <QByteArray>
#include <QDialog>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <functional>
#include <memory>
#include <optional>

#include "retiretier/privacy.hpp"
#include "retiretier/updater.hpp"
#include "mac_update.hpp"

#include <QDateTime>

class QLabel;
class QProcess;
class QProgressBar;
class QPushButton;
class QTemporaryDir;
class QThread;
class QTextBrowser;

namespace retiretier::app {

struct UpdateFetchResult {
  bool ok = false;
  QByteArray body;
  QString error;
};

using UpdateProgressCallback = std::function<void(qint64 received, qint64 total)>;

// Abstract HTTP GET transport for update checks and downloads.
// Injected so unit/UI tests run 100% offline with synthetic fixtures.
class UpdateTransport {
 public:
  virtual ~UpdateTransport() = default;
  virtual void get(const QUrl& url, int timeout_ms,
                   std::function<void(UpdateFetchResult)> done) = 0;
  virtual void get_with_progress(const QUrl& url, int timeout_ms,
                                 UpdateProgressCallback progress,
                                 std::function<void(UpdateFetchResult)> done) {
    (void)progress;
    get(url, timeout_ms, std::move(done));
  }
  virtual void cancel() = 0;
};

// Production HTTPS transport backed by QNetworkAccessManager with strict
// GitHub release host allowlist (including redirects), download progress, and
// inactivity timeouts.
std::shared_ptr<UpdateTransport> make_qt_update_transport(QObject* parent = nullptr);

enum class UpdateStage {
  Offline,
  Idle,
  Checking,
  UpToDate,
  Offering,
  Downloading,
  Installing,
  RestartReady,
  Done,
  Error,
};

class UpdateDialog : public QDialog {
  Q_OBJECT
 public:
  explicit UpdateDialog(const PrivacyPolicy& policy,
                        std::shared_ptr<UpdateTransport> transport,
                        const QString& current_version,
                        const QString& download_dir = {},
                        QWidget* parent = nullptr);
  ~UpdateDialog() override;

  // Updates the active privacy policy (e.g. after Privacy Preferences changes).
  void set_privacy_policy(const PrivacyPolicy& policy);

  // Connects host window callbacks for clean Linux relaunch after install.
  void set_restart_callbacks(std::function<bool()> has_unsaved_changes,
                             std::function<bool()> close_for_restart,
                             std::function<QStringList()> restart_arguments);

  // Starts an explicit check (only runs if policy allows update checks).
  void start_check();

  // Triggers download, signature/binding/SHA-256 verification, and install
  // (or macOS .dmg open) for the currently offered release.
  void start_download_and_verify();

  // Triggers the restart flow when in UpdateStage::RestartReady.
  void restart_now();

  // Cancels an active check or download.
  void cancel_active();

  UpdateStage stage() const { return stage_; }
  QString status_text() const;
  QString verified_file_path() const { return verified_file_path_; }
  QString verified_sha256() const { return verified_sha256_; }
  bool is_busy() const { return busy_; }

  // Exposed for unit/UI tests and verification.
  // Absolute paths only:
  // {"/usr/bin/pkexec", "/usr/lib/retiretier/install-update", <abs .deb>, <sha256>}.
  static QStringList linux_install_command(const QString& deb_path,
                                           const QString& expected_sha256);

  // Copies a verified package into a fresh private (0700) directory and
  // re-verifies its SHA-256 immediately before handing it to the installer.
  static QString stage_verified_package(const QString& path, const QString& expected_sha256,
                                        QTemporaryDir& into, QString* error_out = nullptr);

  // Human-readable byte progress string, e.g. "12.4 MB / 28.1 MB (44%)".
  static QString format_download_progress(qint64 received, qint64 total);

  // Persisted skipped version (QSettings "updates/skipped_version").
  static QString skipped_version();
  static void set_skipped_version(const QString& tag);

  // Startup update check settings. See migrate_update_check_settings().
  static void migrate_update_check_settings();
  static bool startup_update_check_enabled();
  static void set_startup_update_check_enabled(bool enabled);
  static bool startup_update_check_due(const QDateTime& now);
  static void record_startup_update_check(const QDateTime& now);
  static constexpr int kStartupCheckDelayMs = 4000;

  // Quiet background check used at startup. Does not change the dialog UI
  // until a newer release is found, and never shows errors.
  void start_background_check();

  void set_mac_installer_for_test(bool enabled, const QString& bundle = {},
                                  macupdate::Runner runner = {});
  QString mac_updated_bundle() const { return mac_updated_bundle_; }

  // Test hooks (never invoke pkexec or relaunch in automated tests).
  void set_installer_for_test(const QString& program, const QStringList& args);
  void set_running_binary_for_test(const QString& path);
  void set_restart_handler_for_test(std::function<void()> fn);
  void set_open_file_handler_for_test(std::function<bool(const QString&)> fn);
  void set_auto_install_for_test(bool enabled) { auto_install_ = enabled; }
  void set_macos_mode_for_test(bool enabled) { macos_mode_override_ = enabled; }

  QTextBrowser* notes_browser() const { return notes_view_; }
  QProgressBar* progress_bar() const { return progress_bar_; }
  QPushButton* install_button() const { return install_button_; }
  QPushButton* skip_button() const { return skip_button_; }
  QPushButton* retry_button() const { return retry_button_; }
  QPushButton* restart_button() const { return restart_button_; }
  QPushButton* open_folder_button() const { return open_folder_button_; }
  QPushButton* open_release_button() const { return open_release_button_; }
  QPushButton* close_button() const { return close_button_; }

 signals:
  void open_privacy_preferences_requested();
  void stage_changed(retiretier::app::UpdateStage stage);
  void install_finished(bool ok, const QString& message);

 private:
  void set_stage(UpdateStage stage);
  void fit_to_content();
  void show_offline_state();
  void show_offer_state();
  void finish_with_error(const QString& message, bool allow_retry_install = false);
  void enter_fallback(const QString& why);
  void handle_release_json(const UpdateFetchResult& res);
  void fetch_signature_and_verify(const QByteArray& sums_bytes);
  void download_package(const QByteArray& sums_bytes, const MinisignResult& sig_info);
  void run_installer();
  void run_mac_installer(const QString& staged);
  void finish_mac_install(const macupdate::Result& result);
  void open_mac_disk_image(const QString& why);
  void stop_mac_thread();
  void on_installer_finished(int exit_code, bool crashed);
  void open_download_folder();
  void open_release_page();
  void skip_current_version();
  bool is_macos_mode() const;
  std::optional<ReleaseAsset> platform_asset(const ReleaseInfo& info) const;

  PrivacyPolicy policy_;
  std::shared_ptr<UpdateTransport> transport_;
  QString current_version_;
  QString download_dir_;

  QLabel* heading_label_ = nullptr;
  QLabel* subheading_label_ = nullptr;
  QTextBrowser* notes_view_ = nullptr;
  QLabel* status_label_ = nullptr;
  QProgressBar* progress_bar_ = nullptr;
  QLabel* install_note_label_ = nullptr;

  QPushButton* install_button_ = nullptr;
  QPushButton* retry_button_ = nullptr;
  QPushButton* restart_button_ = nullptr;
  QPushButton* skip_button_ = nullptr;
  QPushButton* privacy_button_ = nullptr;
  QPushButton* open_folder_button_ = nullptr;
  QPushButton* open_release_button_ = nullptr;
  QPushButton* close_button_ = nullptr;

  std::optional<ReleaseInfo> latest_release_;
  QString verified_file_path_;
  QString verified_sha256_;
  QString verified_key_id_;
  QString verified_trusted_comment_;
  std::unique_ptr<QTemporaryDir> install_dir_;
  QProcess* installer_process_ = nullptr;

  std::function<bool()> has_unsaved_changes_;
  std::function<bool()> close_for_restart_;
  std::function<QStringList()> restart_arguments_;

  QString test_installer_program_;
  QStringList test_installer_args_;
  QString running_binary_override_;
  std::function<void()> test_restart_handler_;
  std::function<bool(const QString&)> test_open_file_handler_;
  bool auto_install_ = true;
  std::optional<bool> macos_mode_override_;

  UpdateStage stage_ = UpdateStage::Idle;
  bool retry_install_on_error_ = false;
  bool busy_ = false;
  bool alive_ = true;
  bool background_ = false;

  bool mac_installer_for_test_ = false;
  QString mac_bundle_for_test_;
  macupdate::Runner mac_runner_for_test_;
  QThread* mac_thread_ = nullptr;
  std::shared_ptr<macupdate::Control> mac_control_;
  QString mac_updated_bundle_;
};

}  // namespace retiretier::app
