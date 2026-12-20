#pragma once

#include <QByteArray>
#include <QDialog>
#include <QString>
#include <QUrl>
#include <functional>
#include <memory>
#include <optional>

#include "retiretier/privacy.hpp"
#include "retiretier/updater.hpp"

class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace retiretier::app {

struct UpdateFetchResult {
  bool ok = false;
  QByteArray body;
  QString error;
};

// Abstract HTTP GET transport for update checks and downloads.
// Injected so unit/UI tests run 100% offline with synthetic fixtures.
class UpdateTransport {
 public:
  virtual ~UpdateTransport() = default;
  virtual void get(const QUrl& url, int timeout_ms,
                   std::function<void(UpdateFetchResult)> done) = 0;
  virtual void cancel() = 0;
};

// Production HTTPS transport backed by QNetworkAccessManager with strict
// GitHub release host allowlist (including redirects) and timeouts.
std::shared_ptr<UpdateTransport> make_qt_update_transport(QObject* parent = nullptr);

class UpdateDialog : public QDialog {
  Q_OBJECT
 public:
  explicit UpdateDialog(const PrivacyPolicy& policy,
                        std::shared_ptr<UpdateTransport> transport,
                        const QString& current_version,
                        const QString& download_dir = {},
                        QWidget* parent = nullptr);
  ~UpdateDialog() override;

  // Starts an explicit check (only runs if policy allows update checks).
  void start_check();

  // Triggers Download & Verify for the currently offered release.
  void start_download_and_verify();

  QString status_text() const;
  QString verified_file_path() const { return verified_file_path_; }
  bool is_busy() const { return busy_; }

 signals:
  void open_privacy_preferences_requested();

 private:
  void show_offline_state();
  void set_busy(bool busy, const QString& message);
  void finish_with_error(const QString& message);
  void handle_release_json(const UpdateFetchResult& res);
  void fetch_signature_and_verify(const QByteArray& sums_bytes);
  void download_package(const QByteArray& sums_bytes, const MinisignResult& sig_info);
  void open_download_folder();
  std::optional<ReleaseAsset> platform_asset(const ReleaseInfo& info) const;

  PrivacyPolicy policy_;
  std::shared_ptr<UpdateTransport> transport_;
  QString current_version_;
  QString download_dir_;

  QLabel* status_label_ = nullptr;
  QPlainTextEdit* notes_view_ = nullptr;
  QPushButton* download_button_ = nullptr;
  QPushButton* privacy_button_ = nullptr;
  QPushButton* open_folder_button_ = nullptr;
  QPushButton* close_button_ = nullptr;

  std::optional<ReleaseInfo> latest_release_;
  QString verified_file_path_;
  bool busy_ = false;
  bool alive_ = true;
};

}  // namespace retiretier::app
