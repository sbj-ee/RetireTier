#pragma once

#include <QDialog>
#include <QString>
#include <optional>

#include "retiretier/crypto.hpp"

class QCheckBox;
class QLabel;
class QLineEdit;

namespace retiretier::app {

// Converts a QString to UTF-8 inside a SecureBuffer and wipes the temporary QByteArray.
SecureBuffer qstring_to_secure_buffer(const QString& text);

// Overwrites a QLineEdit's text buffer before clearing it.
void clear_line_edit_secure(QLineEdit* edit);

class PassphraseDialog : public QDialog {
  Q_OBJECT

 public:
  enum class Mode {
    Unlock,
    SetNew,
    Change,
  };

  explicit PassphraseDialog(Mode mode, const QString& title, const QString& prompt, QWidget* parent = nullptr);
  ~PassphraseDialog() override;

  void set_error(const QString& message);
  void set_keychain_option(bool available, const QString& backend_name = {});
  bool remember_in_keychain() const;

  // Move out the entered passphrase(s) after exec() == QDialog::Accepted.
  SecureBuffer take_passphrase();
  SecureBuffer take_current_passphrase();

 private:
  void validate_and_accept();
  void wipe_inputs();

  Mode mode_;
  QLabel* error_label_ = nullptr;
  QLineEdit* current_edit_ = nullptr;
  QLineEdit* pass_edit_ = nullptr;
  QLineEdit* confirm_edit_ = nullptr;
  QCheckBox* show_check_ = nullptr;
  QCheckBox* keychain_check_ = nullptr;
  SecureBuffer passphrase_;
  SecureBuffer current_passphrase_;
};

}  // namespace retiretier::app
