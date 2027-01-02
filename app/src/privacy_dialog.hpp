#pragma once

#include <QDialog>
#include <QString>

#include "retiretier/privacy.hpp"

class QCheckBox;
class QLabel;
class QPushButton;

namespace retiretier::app {

class PrivacyDialog : public QDialog {
  Q_OBJECT

 public:
  PrivacyDialog(const PrivacyPolicy& policy, const QString& keychain_backend, bool keychain_available,
                bool has_encrypted_plan, QWidget* parent = nullptr, bool check_at_startup = true);

  PrivacyPolicy policy() const;
  bool check_at_startup() const;

  QCheckBox* update_checks_box() const { return update_checks_; }
  QCheckBox* startup_checks_box() const { return startup_checks_; }
  QCheckBox* rules_checks_box() const { return rules_checks_; }
  QCheckBox* encrypted_only_box() const { return encrypted_only_; }
  QLabel* offline_status_label() const { return offline_status_; }
  QPushButton* forget_keychain_button() const { return forget_keychain_; }

 signals:
  void forget_keychain_requested();

 private:
  void update_offline_status();

  QLabel* offline_status_ = nullptr;
  QCheckBox* update_checks_ = nullptr;
  QCheckBox* startup_checks_ = nullptr;
  QCheckBox* rules_checks_ = nullptr;
  QCheckBox* encrypted_only_ = nullptr;
  QPushButton* forget_keychain_ = nullptr;
};

}  // namespace retiretier::app
