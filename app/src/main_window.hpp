#pragma once

#include <QMainWindow>
#include <QPointer>
#include <functional>
#include <memory>
#include <vector>

#include "annotated_charts.hpp"
#include "best_plan_page.hpp"
#include "claiming_page.hpp"
#include "compare_plans_dialog.hpp"
#include "sankey_chart.hpp"
#include "chart.hpp"
#include "models.hpp"
#include "edit_plan_dialog.hpp"
#include "plan_editor.hpp"
#include "plan_library.hpp"
#include "plan_session.hpp"
#include "retiretier/keychain.hpp"
#include "retiretier/privacy.hpp"
#include "retiretier/citations.hpp"
#include "explain_dialog.hpp"
#include "references_view.hpp"
#include "theme.hpp"
#include "update_dialog.hpp"

class QAction;
class QActionGroup;
class QCheckBox;
class QLineEdit;
class QTimer;
class QCloseEvent;
class QShowEvent;
class QComboBox;
class QSlider;
class QHBoxLayout;
class QProgressBar;
class QPushButton;
class QLabel;
class QSortFilterProxyModel;
class QDoubleSpinBox;
class QSpinBox;
class QTabWidget;
class QTableView;
class QToolButton;

namespace retiretier::app {

class HelpDialog;

// Shows the plans in one file: a summary, the years and the strategies
// compared. Reruns whenever the file is saved; an error in the file shows
// above the last good results.
class MainWindow : public QMainWindow {
  Q_OBJECT

 public:
  explicit MainWindow(const QString& rules_dir, QWidget* parent = nullptr);
  ~MainWindow() override;

  void open(const QString& path);
  // Writes a new plan file and opens it, encrypted when a passphrase is
  // given. Refused without one while only encrypted files are allowed.
  bool create_plan(const QString& path, const nlohmann::json& plan, std::optional<SecureBuffer> passphrase = std::nullopt,
                   QString* error_out = nullptr);
  PlanLibrary& library() { return library_; }
  // After My Plans moved or renamed a file: its saved passphrase follows it,
  // and if it is the plan on show, the window does too.
  void plan_file_moved(const QString& from, const QString& to);
  // Following a rename reloads the plan, which would lose unsaved edits.
  bool open_plan_can_be_renamed() const;
  // The open plan back to a snapshot, or a snapshot opened as a new plan.
  bool restore_open_plan(const QString& snapshot, QString* error);
  bool open_snapshot_copy(const QString& snapshot, QString* error);
  // Opens the user's own copy of the bundled example, made the first time.
  bool open_example(QString* error_out = nullptr);
  // Programmatic / test entry points for encrypted plan workflows.
  bool open_encrypted(const QString& path, SecureBuffer passphrase, QString* error_out = nullptr);
  bool save_encrypted_to(const QString& path, SecureBuffer passphrase);
  bool change_passphrase(SecureBuffer old_pass, SecureBuffer new_pass, QString* error_out = nullptr);
  void lock_plan(const QString& reason = {});
  bool unlock_plan(SecureBuffer passphrase, QString* error_out = nullptr);

  // Privacy, encrypted-only exports/backups, and optional OS keychain entry points.
  PrivacyPolicy privacy_policy() const { return privacy_policy_; }
  void set_privacy_policy(const PrivacyPolicy& policy);
  bool check_network_allowed(NetworkFeature feature, QString* error_out = nullptr) const;
  bool save_plain_to(const QString& path, QString* error_out = nullptr);
  bool create_encrypted_backup(const QString& out_path, SecureBuffer backup_passphrase,
                               QString* error_out = nullptr);
  bool export_report_to(const QString& out_path, bool encrypt, const SecureBuffer* passphrase = nullptr,
                        QString* error_out = nullptr);
  // The selected plan as shown (nominal or start-year dollars) as a PDF.
  // Refused while exports must be encrypted.
  bool export_pdf_report_to(const QString& out_path, QString* error_out = nullptr);
  void set_keychain_store_for_test(std::unique_ptr<KeychainStore> store);
  KeychainStore* keychain_store() const { return keychain_.get(); }
  bool open_with_keychain(const QString& path, QString* error_out = nullptr);
  bool unlock_with_keychain(QString* error_out = nullptr);
  bool store_current_passphrase_in_keychain(QString* error_out = nullptr);
  bool forget_saved_passphrase(QString* message_out = nullptr);
  QLabel* network_badge() const { return network_badge_; }
  QLabel* rules_badge() const { return rules_badge_; }
  QWidget* stale_rules_banner() const { return stale_rules_banner_; }
  QLabel* stale_rules_label() const { return stale_rules_label_; }
  QToolButton* stale_rules_dismiss_button() const { return stale_rules_dismiss_; }
  QToolButton* edit_plan_button() const { return edit_plan_button_; }
  QAction* edit_plan_action() const { return edit_plan_action_; }
  ThemeMode theme_mode() const { return theme_mode_; }
  void set_theme_mode(ThemeMode mode);
  bool is_dark_theme() const { return dark_theme_; }
  QAction* theme_action(ThemeMode mode) const;
  ReferencesView* references_view() const { return references_view_; }
  QTableView* years_view() const { return years_view_; }
  ExplainDialog* active_explain_dialog() const { return active_explain_dialog_; }
  const RuleFreshnessSummary& rule_freshness() const { return rule_freshness_; }
  void set_rules_reference_year_for_test(int year, const QString& date = {});
  bool explain_year_cell(int proxy_row, int proxy_column);
  bool explain_summary_metric(MetricKey metric);
  QPushButton* unlock_keychain_button() const { return unlock_keychain_button_; }

  // Signed in-app updater (Help > Check for Updates; strictly offline by default).
  QAction* check_for_updates_action() const { return check_for_updates_action_; }
  void set_update_transport_for_test(std::shared_ptr<UpdateTransport> transport);
  void set_update_download_dir_for_test(const QString& dir);
  std::unique_ptr<UpdateDialog> create_update_dialog();
  void run_startup_update_check();
  UpdateDialog* startup_update_dialog() const { return startup_update_dialog_.get(); }

  bool is_encrypted() const { return encrypted_; }
  bool is_locked() const { return locked_; }
  int auto_lock_minutes() const { return auto_lock_minutes_; }
  void set_auto_lock_minutes(int minutes);
  void set_auto_lock_ms_for_test(int ms);
  void set_kdf_profile_for_test(KdfProfile profile) { kdf_profile_ = profile; }
  QLabel* security_badge() const { return security_badge_; }
  QWidget* lock_panel() const { return lock_panel_; }
  QLineEdit* unlock_input() const { return unlock_input_; }
  QLabel* unlock_error() const { return unlock_error_; }
  PlanSession& session() { return session_; }

  // For tests: the parts the user reads.
  QTabWidget* tabs() const { return tabs_; }
  QComboBox* plan_picker() const { return plan_picker_; }
  QComboBox* units_picker() const { return units_picker_; }
  QLabel* error_banner() const { return error_; }
  QWidget* welcome_page() const { return empty_; }
  QLabel* summary_value() const { return summary_value_; }
  QLabel* summary_tax() const { return summary_tax_; }
  QLabel* summary_best() const { return summary_best_; }
  QLabel* summary_notes() const { return summary_notes_; }
  QLabel* summary_heirs() const { return summary_heirs_; }
  QLabel* summary_heirs_note() const { return summary_heirs_note_; }
  const YearTableModel& years_model() const { return years_; }
  const CompareModel& compare_model() const { return compare_; }
  const SearchModel& search_model() const { return search_model_; }
  StackedBarChart* balances_chart() const { return balances_chart_; }
  StackedBarChart* tax_chart() const { return tax_chart_; }
  QTabWidget* charts_tabs() const { return charts_tabs_; }
  MagiIrmaaChart* magi_irmaa_chart() const { return magi_irmaa_chart_; }
  ScenarioCompareChart* scenario_compare_chart() const { return scenario_compare_chart_; }
  SankeyChartWidget* sankey_chart() const { return sankey_chart_; }
  QComboBox* sankey_year_picker() const { return sankey_year_picker_; }
  QSlider* sankey_year_slider() const { return sankey_year_slider_; }
  QComboBox* compare_metric_picker() const { return compare_metric_picker_; }
  QCheckBox* compare_annotations_toggle() const { return compare_annotations_toggle_; }
  const std::vector<QCheckBox*>& variant_toggles() const { return variant_toggles_; }
  QCheckBox* search_toggle() const { return search_toggle_; }
  QLabel* search_summary() const { return search_summary_; }
  QWidget* compare_page() const { return compare_page_; }
  QWidget* charts_page() const { return charts_page_; }
  QWidget* search_page() const { return search_page_; }
  BestPlanPage* best_plan_page() const { return best_plan_page_; }
  ClaimingPage* claiming_page() const { return claiming_page_; }
  ComparePlansDialog* compare_plans() const { return compare_plans_; }  // while it is open
  QWidget* stress_page() const { return stress_page_; }
  QCheckBox* stress_toggle() const { return stress_toggle_; }
  QSpinBox* stress_stocks() const { return stress_stocks_; }
  QComboBox* stress_method() const { return stress_method_; }
  QCheckBox* stress_historical_inflation() const { return stress_historical_inflation_; }
  QSpinBox* stress_runs() const { return stress_runs_; }
  QSpinBox* stress_seed() const { return stress_seed_; }
  QDoubleSpinBox* stress_fee() const { return stress_fee_; }
  QDoubleSpinBox* stress_mean() const { return stress_mean_; }
  QDoubleSpinBox* stress_stddev() const { return stress_stddev_; }
  QPushButton* stress_save() const { return stress_save_; }
  QLabel* stress_summary() const { return stress_summary_; }
  QTabWidget* stress_chart_tabs() const { return stress_chart_tabs_; }
  FanChart* stress_fan_chart() const { return stress_fan_chart_; }
  RangeChart* stress_chart() const { return stress_chart_; }
  const StressModel& stress_model() const { return stress_model_; }
  // The market history the stress test reads; empty if none was found.
  const QString& returns_file() const { return returns_file_; }
  void set_returns_file(const QString& path);
  QProgressBar* busy() const { return busy_; }
  PlanEditor* editor() const { return editor_; }
  EditPlanDialog* edit_plan_dialog() const { return edit_plan_dialog_; }
  void open_edit_plan_dialog();
  const SessionResult* result() const { return result_.get(); }
  bool showing_real() const;

 protected:
  void closeEvent(QCloseEvent* event) override;
  void showEvent(QShowEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void choose_file();
  void new_plan_dialog();
  void compare_plans_dialog(const QString& with = {});
  std::optional<SecureBuffer> passphrase_for(const QString& path, QWidget* parent);
  bool locks_when_idle() const { return (encrypted_ && !locked_) || compare_shows_encrypted_; }
  void my_plans_dialog();
  void snapshots_dialog();
  void show_help(const QString& page);
  void remember_opened(const QString& path);  // as the last plan, and in My Plans
  void save_as();
  void save_encrypted_dialog();
  void change_passphrase_dialog();
  void create_backup_dialog();
  void export_report_dialog(bool force_encrypted);
  void export_pdf_dialog();
  void privacy_preferences_dialog();
  void check_for_updates_dialog();
  void about_dialog();
  void load_privacy_policy();
  void schedule_startup_update_check();
  void save_privacy_policy() const;
  bool has_keychain_entry_for_current_plan() const;
  void try_unlock_from_panel();
  void update_security_ui();
  void reset_idle_timer();
  void wipe_displayed_data();
  // Asks about uncommitted editor edits (Save / Discard / Cancel); false means stay.
  bool confirm_unsaved();
  void update_window_title();
  // Shrinks and moves the window so it fits inside the current screen.
  void fit_to_screen();
  void choose_rules();
  void refresh_rules_info();
  void open_explain_dialog(const CalculationExplanation& explanation);
  void finished(std::shared_ptr<const SessionResult> result);
  void failed(const QString& message);
  void show_selection();
  void fill_summary(const Plan& plan, const PlanResult& r);
  void fill_summary_best();
  void hide_empty_year_columns();
  void fill_charts(const Plan& plan, const PlanResult& r);
  void fill_scenario_compare();
  void rebuild_variant_toggles();
  void export_chart_png(const QString& suggested_name, const std::function<bool(const QString&)>& saver);
  void fill_search();
  void fill_stress();
  void apply_stress();
  StressSpec stress_spec() const;  // the settings as shown
  void show_stress_spec(const StressSpec& spec);
  void enable_stress_controls();
  // The plan's saved settings into the controls, when they are new to the
  // window; otherwise what the user has set stays.
  void sync_stress_settings();
  void save_stress_settings();
  void update_stress_save();
  const std::vector<PlanResult>& shown_results() const;

  bool fitted_once_ = false;
  PlanSession session_;
  PlanLibrary library_;
  HelpDialog* help_ = nullptr;  // made when first asked for
  QAction* snapshots_action_ = nullptr;
  QLabel* summary_own_note_ = nullptr;  // the user's note about the plan on show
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
  BestPlanPage* best_plan_page_ = nullptr;
  ClaimingPage* claiming_page_ = nullptr;
  QPointer<ComparePlansDialog> compare_plans_;
  bool compare_shows_encrypted_ = false;  // so it is closed when no one is there
  QAction* best_plan_action_ = nullptr;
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
  SankeyChartWidget* sankey_chart_ = nullptr;
  QComboBox* sankey_year_picker_ = nullptr;
  QSlider* sankey_year_slider_ = nullptr;
  QPushButton* sankey_prev_btn_ = nullptr;
  QPushButton* sankey_next_btn_ = nullptr;
  QLabel* sankey_note_ = nullptr;
  QCheckBox* search_toggle_ = nullptr;
  QWidget *search_toggle_row_ = nullptr, *search_start_ = nullptr;  // shown while on / while off
  QWidget *stress_toggle_row_ = nullptr, *stress_start_ = nullptr;
  QLabel* search_summary_ = nullptr;
  QTableView* search_view_ = nullptr;
  QSortFilterProxyModel* search_sorted_ = nullptr;
  QWidget* stress_page_ = nullptr;
  QCheckBox* stress_toggle_ = nullptr;
  QSpinBox* stress_stocks_ = nullptr;
  QComboBox* stress_method_ = nullptr;
  QCheckBox* stress_historical_inflation_ = nullptr;
  QSpinBox* stress_runs_ = nullptr;
  QSpinBox* stress_seed_ = nullptr;
  QDoubleSpinBox* stress_fee_ = nullptr;
  QDoubleSpinBox* stress_mean_ = nullptr;
  QDoubleSpinBox* stress_stddev_ = nullptr;
  QPushButton* stress_save_ = nullptr;
  nlohmann::json stress_defaults_;  // as the controls start
  nlohmann::json stress_loaded_;    // as the controls stood when last saved or loaded
  nlohmann::json stress_saved_;     // the open plan's `stress_test`; null for none
  QString stress_path_;             // the plan it came from
  QLabel* stress_summary_ = nullptr;
  QTabWidget* stress_chart_tabs_ = nullptr;
  FanChart* stress_fan_chart_ = nullptr;
  RangeChart* stress_chart_ = nullptr;
  QTableView* stress_view_ = nullptr;
  QSortFilterProxyModel* stress_sorted_ = nullptr;
  QProgressBar* busy_ = nullptr;
  EditPlanDialog* edit_plan_dialog_ = nullptr;
  PlanEditor* editor_ = nullptr;
  QAction* edit_plan_action_ = nullptr;
  QComboBox* plan_picker_ = nullptr;
  QComboBox* units_picker_ = nullptr;
  QLabel* error_ = nullptr;
  QWidget* empty_ = nullptr;  // the welcome page
  QLabel* summary_title_ = nullptr;
  QLabel* summary_units_ = nullptr;
  QLabel* summary_best_ = nullptr;
  QLabel* summary_value_ = nullptr;
  QLabel* summary_value_note_ = nullptr;
  QLabel* summary_tax_ = nullptr;
  QLabel* summary_funded_ = nullptr;
  QLabel* summary_balances_ = nullptr;
  QLabel* summary_heirs_ = nullptr;
  QLabel* summary_heirs_note_ = nullptr;
  QLabel* summary_notes_ = nullptr;
  QLabel* status_ = nullptr;
  QLabel* security_badge_ = nullptr;
  QLabel* network_badge_ = nullptr;
  QLabel* rules_badge_ = nullptr;
  QWidget* stale_rules_banner_ = nullptr;
  QLabel* stale_rules_label_ = nullptr;
  QToolButton* stale_rules_dismiss_ = nullptr;
  bool stale_rules_dismissed_ = false;
  QToolButton* edit_plan_button_ = nullptr;
  ThemeMode theme_mode_ = ThemeMode::System;
  bool dark_theme_ = false;
  QActionGroup* theme_group_ = nullptr;
  QAction* theme_system_action_ = nullptr;
  QAction* theme_light_action_ = nullptr;
  QAction* theme_dark_action_ = nullptr;
  ReferencesView* references_view_ = nullptr;
  QTableView* years_view_ = nullptr;
  QLabel* years_hidden_ = nullptr;  // which columns are not shown
  bool show_empty_columns_ = false;
  QPointer<ExplainDialog> active_explain_dialog_;
  QString loaded_catalog_rules_dir_;
  CitationCatalog citation_catalog_;
  RuleFreshnessSummary rule_freshness_;
  int rules_ref_year_override_ = 0;
  QString rules_ref_date_override_;

  // Encrypted plan & auto-lock state.
  bool encrypted_ = false;
  bool locked_ = false;
  KdfProfile kdf_profile_ = KdfProfile::Moderate;
  std::optional<SecureBuffer> passphrase_;
  std::optional<std::string> locked_dirty_envelope_;
  QTimer* idle_timer_ = nullptr;
  int auto_lock_minutes_ = 15;
  int auto_lock_ms_override_ = -1;

  // Lock screen overlay widget.
  QWidget* lock_panel_ = nullptr;
  QLabel* lock_reason_label_ = nullptr;
  QLineEdit* unlock_input_ = nullptr;
  QLabel* unlock_error_ = nullptr;
  QPushButton* unlock_keychain_button_ = nullptr;

  // Security menu actions.
  QAction* save_encrypted_action_ = nullptr;
  QAction* change_passphrase_action_ = nullptr;
  QAction* lock_now_action_ = nullptr;
  QActionGroup* auto_lock_group_ = nullptr;
  QAction* create_backup_action_ = nullptr;
  QAction* export_report_action_ = nullptr;
  QAction* export_encrypted_report_action_ = nullptr;
  QAction* export_pdf_action_ = nullptr;
  QAction* forget_keychain_action_ = nullptr;
  QAction* check_for_updates_action_ = nullptr;

  // Privacy policy and optional OS keychain.
  PrivacyPolicy privacy_policy_{};
  std::unique_ptr<KeychainStore> keychain_;
  std::shared_ptr<UpdateTransport> update_transport_;
  QString update_download_dir_override_;
  std::unique_ptr<UpdateDialog> startup_update_dialog_;
};

}  // namespace retiretier::app
