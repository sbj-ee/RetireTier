#pragma once

#include <QMainWindow>
#include <memory>

#include "models.hpp"
#include "plan_session.hpp"

class QComboBox;
class QLabel;
class QSortFilterProxyModel;
class QTabWidget;
class QTableView;

namespace retiretier::app {

// Shows the plans in one file: a summary, the years and the strategies
// compared. Reruns whenever the file is saved; an error in the file shows
// above the last good results.
class MainWindow : public QMainWindow {
  Q_OBJECT

 public:
  explicit MainWindow(const QString& rules_dir, QWidget* parent = nullptr);

  void open(const QString& path);
  PlanSession& session() { return session_; }

  // For tests: the parts the user reads.
  QTabWidget* tabs() const { return tabs_; }
  QComboBox* plan_picker() const { return plan_picker_; }
  QComboBox* units_picker() const { return units_picker_; }
  QLabel* error_banner() const { return error_; }
  QLabel* summary_value() const { return summary_value_; }
  const YearTableModel& years_model() const { return years_; }
  const CompareModel& compare_model() const { return compare_; }
  const SessionResult* result() const { return result_.get(); }
  bool showing_real() const;

 private:
  void choose_file();
  void choose_rules();
  void finished(std::shared_ptr<const SessionResult> result);
  void failed(const QString& message);
  void show_selection();
  void fill_summary(const Plan& plan, const PlanResult& r);
  const std::vector<PlanResult>& shown_results() const;

  PlanSession session_;
  std::shared_ptr<const SessionResult> result_;
  YearTableModel years_;
  CompareModel compare_;
  QSortFilterProxyModel* years_sorted_ = nullptr;
  QSortFilterProxyModel* compare_sorted_ = nullptr;
  QTabWidget* tabs_ = nullptr;
  QWidget* summary_page_ = nullptr;
  QWidget* compare_page_ = nullptr;
  QComboBox* plan_picker_ = nullptr;
  QComboBox* units_picker_ = nullptr;
  QLabel* error_ = nullptr;
  QLabel* empty_ = nullptr;
  QLabel* summary_title_ = nullptr;
  QLabel* summary_units_ = nullptr;
  QLabel* summary_value_ = nullptr;
  QLabel* summary_value_note_ = nullptr;
  QLabel* summary_tax_ = nullptr;
  QLabel* summary_funded_ = nullptr;
  QLabel* summary_balances_ = nullptr;
  QLabel* summary_notes_ = nullptr;
  QLabel* status_ = nullptr;
};

}  // namespace retiretier::app
