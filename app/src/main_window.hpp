#pragma once

#include <QMainWindow>
#include <functional>
#include <memory>
#include <vector>

#include "annotated_charts.hpp"
#include "chart.hpp"
#include "models.hpp"
#include "plan_editor.hpp"
#include "plan_session.hpp"

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QDockWidget;
class QHBoxLayout;
class QProgressBar;
class QPushButton;
class QLabel;
class QSortFilterProxyModel;
class QSpinBox;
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
  const SearchModel& search_model() const { return search_model_; }
  StackedBarChart* balances_chart() const { return balances_chart_; }
  StackedBarChart* tax_chart() const { return tax_chart_; }
  QTabWidget* charts_tabs() const { return charts_tabs_; }
  MagiIrmaaChart* magi_irmaa_chart() const { return magi_irmaa_chart_; }
  ScenarioCompareChart* scenario_compare_chart() const { return scenario_compare_chart_; }
  QComboBox* compare_metric_picker() const { return compare_metric_picker_; }
  QCheckBox* compare_annotations_toggle() const { return compare_annotations_toggle_; }
  const std::vector<QCheckBox*>& variant_toggles() const { return variant_toggles_; }
  QCheckBox* search_toggle() const { return search_toggle_; }
  QLabel* search_summary() const { return search_summary_; }
  QWidget* compare_page() const { return compare_page_; }
  QWidget* charts_page() const { return charts_page_; }
  QWidget* search_page() const { return search_page_; }
  QWidget* stress_page() const { return stress_page_; }
  QCheckBox* stress_toggle() const { return stress_toggle_; }
  QSpinBox* stress_stocks() const { return stress_stocks_; }
  QComboBox* stress_method() const { return stress_method_; }
  QSpinBox* stress_runs() const { return stress_runs_; }
  QSpinBox* stress_seed() const { return stress_seed_; }
  QLabel* stress_summary() const { return stress_summary_; }
  RangeChart* stress_chart() const { return stress_chart_; }
  const StressModel& stress_model() const { return stress_model_; }
  // The market history the stress test reads; empty if none was found.
  const QString& returns_file() const { return returns_file_; }
  void set_returns_file(const QString& path);
  QProgressBar* busy() const { return busy_; }
  PlanEditor* editor() const { return editor_; }
  QDockWidget* editor_dock() const { return editor_dock_; }
  const SessionResult* result() const { return result_.get(); }
  bool showing_real() const;

 protected:
  void closeEvent(QCloseEvent* event) override;

 private:
  void choose_file();
  void save_as();
  // Asks about uncommitted editor edits (Save / Discard / Cancel); false means stay.
  bool confirm_unsaved();
  void update_window_title();
  void choose_rules();
  void finished(std::shared_ptr<const SessionResult> result);
  void failed(const QString& message);
  void show_selection();
  void fill_summary(const Plan& plan, const PlanResult& r);
  void fill_charts(const Plan& plan, const PlanResult& r);
  void fill_scenario_compare();
  void rebuild_variant_toggles();
  void export_chart_png(const QString& suggested_name, const std::function<bool(const QString&)>& saver);
  void fill_search();
  void fill_stress();
  void apply_stress();
  const std::vector<PlanResult>& shown_results() const;

  PlanSession session_;
  std::shared_ptr<const SessionResult> result_;
  YearTableModel years_;
  CompareModel compare_;
  SearchModel search_model_;
  StressModel stress_model_;
  QString returns_file_;
  QSortFilterProxyModel* years_sorted_ = nullptr;
  QSortFilterProxyModel* compare_sorted_ = nullptr;
  QTabWidget* tabs_ = nullptr;
  QWidget* summary_page_ = nullptr;
  QWidget* compare_page_ = nullptr;
  QWidget* charts_page_ = nullptr;
  QWidget* search_page_ = nullptr;
  StackedBarChart* balances_chart_ = nullptr;
  StackedBarChart* tax_chart_ = nullptr;
  QTabWidget* charts_tabs_ = nullptr;
  QLabel* charts_note_ = nullptr;
  MagiIrmaaChart* magi_irmaa_chart_ = nullptr;
  QLabel* magi_irmaa_note_ = nullptr;
  ScenarioCompareChart* scenario_compare_chart_ = nullptr;
  QComboBox* compare_metric_picker_ = nullptr;
  QCheckBox* compare_annotations_toggle_ = nullptr;
  QWidget* variant_toggles_bar_ = nullptr;
  QHBoxLayout* variant_toggles_layout_ = nullptr;
  std::vector<QCheckBox*> variant_toggles_;
  QLabel* scenario_compare_note_ = nullptr;
  QCheckBox* search_toggle_ = nullptr;
  QLabel* search_summary_ = nullptr;
  QTableView* search_view_ = nullptr;
  QSortFilterProxyModel* search_sorted_ = nullptr;
  QWidget* stress_page_ = nullptr;
  QCheckBox* stress_toggle_ = nullptr;
  QSpinBox* stress_stocks_ = nullptr;
  QComboBox* stress_method_ = nullptr;
  QSpinBox* stress_runs_ = nullptr;
  QSpinBox* stress_seed_ = nullptr;
  QLabel* stress_summary_ = nullptr;
  RangeChart* stress_chart_ = nullptr;
  QTableView* stress_view_ = nullptr;
  QSortFilterProxyModel* stress_sorted_ = nullptr;
  QProgressBar* busy_ = nullptr;
  PlanEditor* editor_ = nullptr;
  QDockWidget* editor_dock_ = nullptr;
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
