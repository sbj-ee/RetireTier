#pragma once

#include <QDate>
#include <QDialog>
#include <nlohmann/json.hpp>
#include <optional>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;

namespace retiretier::app {

// "$900,000", "900000" or "900,000.50" as the plan file writes it; nullopt if
// it is not an amount of zero or more.
std::optional<QString> typed_dollars(const QString& text);

// The few facts a plan can start from: who, when born, balances, Social
// Security, spending. Everything else is added later in Edit Plan.
class NewPlanDialog : public QDialog {
  Q_OBJECT

 public:
  // must_encrypt: privacy preferences allow only encrypted plan files.
  explicit NewPlanDialog(const QDate& today, bool must_encrypt, QWidget* parent = nullptr);

  // The plan as entered, checked by the engine's own reader; nullopt and a
  // message when something is missing or wrong.
  std::optional<nlohmann::json> plan(QString* error) const;
  bool encrypt() const;
  QString plan_name() const;  // the file's name
  void set_error(const QString& message);
  QLabel* error_label() const { return error_; }

 public slots:
  void accept() override;  // stays open, saying why, until plan() is good

 private:
  struct PersonFields {
    QGroupBox* box = nullptr;
    QLineEdit *name = nullptr, *birth = nullptr, *traditional = nullptr, *roth = nullptr, *ss = nullptr,
              *ss_from = nullptr;
  };
  bool joint() const;
  void update_controls();

  QLineEdit* name_ = nullptr;
  QComboBox* status_ = nullptr;
  QComboBox* state_ = nullptr;
  QLineEdit* first_year_ = nullptr;
  QLineEdit* last_age_ = nullptr;
  PersonFields people_[2];
  QLineEdit* spending_ = nullptr;
  QLineEdit* cash_ = nullptr;
  QLineEdit* return_ = nullptr;
  QLineEdit* inflation_ = nullptr;
  QCheckBox* encrypt_ = nullptr;
  QLabel* balances_note_ = nullptr;
  QLabel* error_ = nullptr;
};

}  // namespace retiretier::app
