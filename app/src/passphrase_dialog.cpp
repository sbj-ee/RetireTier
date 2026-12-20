#include "passphrase_dialog.hpp"

#include <QByteArray>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace retiretier::app {

SecureBuffer qstring_to_secure_buffer(const QString& text) {
  QByteArray utf8 = text.toUtf8();
  SecureBuffer buf = SecureBuffer::from_bytes(reinterpret_cast<const std::uint8_t*>(utf8.constData()),
                                              static_cast<std::size_t>(utf8.size()));
  if (!utf8.isEmpty()) {
    secure_zero(utf8.data(), static_cast<std::size_t>(utf8.size()));
    utf8.clear();
  }
  return buf;
}

void clear_line_edit_secure(QLineEdit* edit) {
  if (edit == nullptr) return;
  const qsizetype n = edit->text().size();
  if (n > 0) {
    edit->setText(QString(n, QLatin1Char(' ')));
  }
  edit->clear();
}

PassphraseDialog::PassphraseDialog(Mode mode, const QString& title, const QString& prompt, QWidget* parent)
    : QDialog(parent), mode_(mode) {
  setWindowTitle(title);
  setModal(true);
  setMinimumWidth(380);

  auto* layout = new QVBoxLayout(this);
  auto* prompt_label = new QLabel(prompt, this);
  prompt_label->setWordWrap(true);
  layout->addWidget(prompt_label);

  error_label_ = new QLabel(this);
  error_label_->setWordWrap(true);
  error_label_->setStyleSheet(QStringLiteral("QLabel { color: #b00020; }"));
  error_label_->hide();
  layout->addWidget(error_label_);

  auto* form = new QFormLayout();
  if (mode_ == Mode::Change) {
    current_edit_ = new QLineEdit(this);
    current_edit_->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Current passphrase:"), current_edit_);
  }

  pass_edit_ = new QLineEdit(this);
  pass_edit_->setEchoMode(QLineEdit::Password);
  form->addRow(mode_ == Mode::Unlock ? tr("Passphrase:") : tr("New passphrase:"), pass_edit_);

  if (mode_ == Mode::SetNew || mode_ == Mode::Change) {
    confirm_edit_ = new QLineEdit(this);
    confirm_edit_->setEchoMode(QLineEdit::Password);
    form->addRow(tr("Confirm passphrase:"), confirm_edit_);
  }
  layout->addLayout(form);

  show_check_ = new QCheckBox(tr("Show passphrase"), this);
  connect(show_check_, &QCheckBox::toggled, this, [this](bool on) {
    const auto echo = on ? QLineEdit::Normal : QLineEdit::Password;
    if (current_edit_) current_edit_->setEchoMode(echo);
    if (pass_edit_) pass_edit_->setEchoMode(echo);
    if (confirm_edit_) confirm_edit_->setEchoMode(echo);
  });
  layout->addWidget(show_check_);

  if (mode_ == Mode::Unlock || mode_ == Mode::SetNew) {
    keychain_check_ = new QCheckBox(tr("Remember passphrase in OS keychain"), this);
    keychain_check_->setChecked(false);
    keychain_check_->hide();
    layout->addWidget(keychain_check_);
  }

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  if (mode_ == Mode::Unlock) {
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Unlock"));
  }
  connect(buttons, &QDialogButtonBox::accepted, this, &PassphraseDialog::validate_and_accept);
  connect(buttons, &QDialogButtonBox::rejected, this, [this] {
    wipe_inputs();
    passphrase_.clear();
    current_passphrase_.clear();
    reject();
  });
  layout->addWidget(buttons);

  if (current_edit_) {
    current_edit_->setFocus();
  } else {
    pass_edit_->setFocus();
  }
}

PassphraseDialog::~PassphraseDialog() {
  wipe_inputs();
  passphrase_.clear();
  current_passphrase_.clear();
}

void PassphraseDialog::set_error(const QString& message) {
  if (message.isEmpty()) {
    error_label_->hide();
  } else {
    error_label_->setText(message);
    error_label_->show();
  }
}

void PassphraseDialog::set_keychain_option(bool available, const QString& backend_name) {
  if (!keychain_check_) return;
  keychain_check_->setChecked(false);
  if (available) {
    keychain_check_->setText(backend_name.isEmpty()
                                 ? tr("Remember passphrase in OS keychain")
                                 : tr("Remember passphrase in %1").arg(backend_name));
    keychain_check_->setEnabled(true);
    keychain_check_->show();
  } else {
    keychain_check_->setEnabled(false);
    keychain_check_->hide();
  }
}

bool PassphraseDialog::remember_in_keychain() const {
  return keychain_check_ != nullptr && keychain_check_->isVisible() && keychain_check_->isEnabled() &&
         keychain_check_->isChecked();
}

SecureBuffer PassphraseDialog::take_passphrase() { return std::move(passphrase_); }

SecureBuffer PassphraseDialog::take_current_passphrase() { return std::move(current_passphrase_); }

void PassphraseDialog::validate_and_accept() {
  if (mode_ == Mode::Change) {
    SecureBuffer cur = qstring_to_secure_buffer(current_edit_->text());
    if (cur.empty()) {
      set_error(tr("Enter the current passphrase."));
      return;
    }
    current_passphrase_ = std::move(cur);
  }

  SecureBuffer p = qstring_to_secure_buffer(pass_edit_->text());
  if (p.empty()) {
    current_passphrase_.clear();
    set_error(tr("Passphrase must not be empty."));
    return;
  }

  if (confirm_edit_) {
    SecureBuffer c = qstring_to_secure_buffer(confirm_edit_->text());
    if (!p.equals(c)) {
      p.clear();
      c.clear();
      current_passphrase_.clear();
      set_error(tr("Passphrases do not match."));
      return;
    }
    c.clear();
  }

  passphrase_ = std::move(p);
  wipe_inputs();
  accept();
}

void PassphraseDialog::wipe_inputs() {
  clear_line_edit_secure(current_edit_);
  clear_line_edit_secure(pass_edit_);
  clear_line_edit_secure(confirm_edit_);
}

}  // namespace retiretier::app
