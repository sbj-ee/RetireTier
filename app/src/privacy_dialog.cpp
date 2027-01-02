#include "privacy_dialog.hpp"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace retiretier::app {

PrivacyDialog::PrivacyDialog(const PrivacyPolicy& policy, const QString& keychain_backend, bool keychain_available,
                             bool has_encrypted_plan, QWidget* parent, bool check_at_startup)
    : QDialog(parent) {
  setWindowTitle(tr("Privacy Preferences"));
  setModal(true);
  setMinimumWidth(460);

  auto* layout = new QVBoxLayout(this);

  // Network switches group (offline by default).
  auto* net_group = new QGroupBox(tr("Network Access"), this);
  auto* net_layout = new QVBoxLayout(net_group);

  offline_status_ = new QLabel(net_group);
  offline_status_->setWordWrap(true);
  QFont sf = offline_status_->font();
  sf.setBold(true);
  offline_status_->setFont(sf);
  net_layout->addWidget(offline_status_);

  update_checks_ = new QCheckBox(tr("Allow app update checks"), net_group);
  update_checks_->setChecked(policy.network.allow_update_checks);
  net_layout->addWidget(update_checks_);

  startup_checks_ = new QCheckBox(tr("Check for updates at startup"), net_group);
  startup_checks_->setChecked(check_at_startup);
  startup_checks_->setEnabled(policy.network.allow_update_checks);
  net_layout->addWidget(startup_checks_);

  rules_checks_ = new QCheckBox(tr("Allow tax-rule update checks"), net_group);
  rules_checks_->setChecked(policy.network.allow_rules_update_checks);
  net_layout->addWidget(rules_checks_);

  auto* net_note = new QLabel(
      tr("The startup update check is RetireTier's only automatic network access. It contacts the "
         "GitHub releases API for sbj-ee/RetireTier, at most once a day, a few seconds after launch. "
         "It is on by default. Turn it off by clearing \"Check for updates at startup\". "
         "Clearing \"Allow app update checks\" also stops Help > Check for Updates. "
         "Tax-rule update checks stay off unless you turn them on, and nothing else uses the network. "
         "RetireTier never transmits plan files, balances, or passphrases."),
      net_group);
  net_note->setWordWrap(true);
  net_layout->addWidget(net_note);
  layout->addWidget(net_group);

  connect(update_checks_, &QCheckBox::toggled, this, [this](bool on) {
    startup_checks_->setEnabled(on);
    update_offline_status();
  });
  connect(startup_checks_, &QCheckBox::toggled, this, [this] { update_offline_status(); });
  connect(rules_checks_, &QCheckBox::toggled, this, [this] { update_offline_status(); });
  update_offline_status();

  // Exports & backups group.
  auto* exp_group = new QGroupBox(tr("Exports && Backups"), this);
  auto* exp_layout = new QVBoxLayout(exp_group);

  encrypted_only_ = new QCheckBox(tr("Encrypted-only exports and backups"), exp_group);
  encrypted_only_->setChecked(policy.encrypted_only_exports);
  exp_layout->addWidget(encrypted_only_);

  auto* exp_note = new QLabel(
      tr("When enabled, plaintext JSON Save As, PNG chart exports, and unencrypted HTML report exports are blocked. "
         "Use Save Encrypted, Create Encrypted Backup, or Export Encrypted HTML Report instead."),
      exp_group);
  exp_note->setWordWrap(true);
  exp_layout->addWidget(exp_note);
  layout->addWidget(exp_group);

  // OS Keychain group.
  auto* kc_group = new QGroupBox(tr("OS Keychain (Opt-In)"), this);
  auto* kc_layout = new QVBoxLayout(kc_group);
  auto* kc_status = new QLabel(
      tr("Backend: %1 (%2)")
          .arg(keychain_backend, keychain_available ? tr("available") : tr("unavailable")),
      kc_group);
  kc_status->setWordWrap(true);
  kc_layout->addWidget(kc_status);

  forget_keychain_ = new QPushButton(tr("Forget Saved Passphrase for Current Plan"), kc_group);
  forget_keychain_->setEnabled(keychain_available && has_encrypted_plan);
  connect(forget_keychain_, &QPushButton::clicked, this, [this] { emit forget_keychain_requested(); });
  kc_layout->addWidget(forget_keychain_);
  layout->addWidget(kc_group);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget(buttons);
}

PrivacyPolicy PrivacyDialog::policy() const {
  PrivacyPolicy p;
  p.network.allow_update_checks = update_checks_->isChecked();
  p.network.allow_rules_update_checks = rules_checks_->isChecked();
  p.encrypted_only_exports = encrypted_only_->isChecked();
  return p;
}

bool PrivacyDialog::check_at_startup() const { return startup_checks_->isChecked(); }

void PrivacyDialog::update_offline_status() {
  const bool offline = !update_checks_->isChecked() && !rules_checks_->isChecked();
  if (offline) {
    offline_status_->setText(tr("Update checks are off. No network requests are permitted."));
  } else if (update_checks_->isChecked() && startup_checks_->isChecked() && !rules_checks_->isChecked()) {
    offline_status_->setText(tr("Startup update checks are on. This is the only automatic network access."));
  } else {
    offline_status_->setText(tr("Update checks enabled (plan data is never transmitted)."));
  }
}

}  // namespace retiretier::app
