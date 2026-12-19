#include "main_window.hpp"

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDockWidget>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableView>
#include <QTime>
#include <QToolBar>
#include <QVBoxLayout>
#include <limits>

#include "format.hpp"

namespace retiretier::app {

namespace {

QLabel* make_label(QWidget* parent, const QString& text = {}) {
  auto* l = new QLabel(text, parent);
  l->setTextInteractionFlags(Qt::TextSelectableByMouse);
  l->setWordWrap(true);
  return l;
}

QTableView* make_table(QWidget* parent, QSortFilterProxyModel* proxy) {
  auto* view = new QTableView(parent);
  proxy->setSortRole(kRawRole);
  view->setModel(proxy);
  view->setSortingEnabled(true);
  view->sortByColumn(-1, Qt::AscendingOrder);  // file order until a header is clicked
  view->setAlternatingRowColors(true);
  view->setSelectionBehavior(QAbstractItemView::SelectRows);
  view->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  view->verticalHeader()->setVisible(false);
  return view;
}

}  // namespace

MainWindow::MainWindow(const QString& rules_dir, QWidget* parent)
    : QMainWindow(parent), session_(rules_dir), returns_file_(default_returns_file(QCoreApplication::applicationDirPath())) {
  setWindowTitle(QStringLiteral("RetireTier"));
  resize(1280, 780);

#ifndef Q_OS_MACOS
  // Some Linux desktops advertise a global menu they never show; keep it in the window.
  menuBar()->setNativeMenuBar(false);
#endif
  auto* file = menuBar()->addMenu(tr("&File"));
  auto* open_action = file->addAction(tr("&Open plan…"), this, [this] { choose_file(); });
  open_action->setShortcut(QKeySequence::Open);
  auto* save_action = file->addAction(tr("&Save"), this, [this] { editor_->commit_pending(); });
  save_action->setShortcut(QKeySequence::Save);
  auto* save_as_action = file->addAction(tr("Save &As…"), this, [this] { save_as(); });
  save_as_action->setShortcut(QKeySequence::SaveAs);
  file->addSeparator();
  auto* reload = file->addAction(tr("&Run again"), this, [this] { session_.rerun(); });
  reload->setShortcut(QKeySequence::Refresh);
  file->addAction(tr("Rules &folder…"), this, [this] { choose_rules(); });
  file->addSeparator();
  auto* quit = file->addAction(tr("&Quit"), this, [this] { close(); });
  quit->setShortcut(QKeySequence::Quit);

  auto* edit_menu = menuBar()->addMenu(tr("&Edit"));
  auto* undo = edit_menu->addAction(tr("&Undo change to the plan"), this, [this] { editor_->undo(); });
  undo->setShortcut(QKeySequence::Undo);
  auto* redo = edit_menu->addAction(tr("&Redo change to the plan"), this, [this] { editor_->redo(); });
  redo->setShortcut(QKeySequence::Redo);
  undo->setEnabled(false);
  redo->setEnabled(false);
  auto* revert = edit_menu->addAction(tr("Re&vert unsaved edits"), this, [this] { editor_->revert_pending(); });
  revert->setEnabled(false);

  auto* bar = addToolBar(tr("View"));
  bar->setMovable(false);
  bar->addWidget(new QLabel(tr(" Plan "), bar));
  plan_picker_ = new QComboBox(bar);
  plan_picker_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  plan_picker_->setToolTip(tr("The plan the summary and year-by-year tabs show"));
  bar->addWidget(plan_picker_);
  bar->addSeparator();
  bar->addWidget(new QLabel(tr(" Dollars "), bar));
  units_picker_ = new QComboBox(bar);
  units_picker_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  bar->addWidget(units_picker_);
  connect(plan_picker_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { show_selection(); });
  connect(units_picker_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { show_selection(); });

  auto* central = new QWidget(this);
  auto* layout = new QVBoxLayout(central);
  error_ = make_label(central);
  error_->setObjectName(QStringLiteral("error"));
  error_->setFrameShape(QFrame::StyledPanel);
  error_->setStyleSheet(QStringLiteral("QLabel#error { padding: 8px; border: 1px solid palette(mid); }"));
  error_->hide();
  layout->addWidget(error_);
  empty_ = make_label(central, tr("Open a plan file (File > Open plan…). RetireTier runs it, and runs it again "
                                  "each time you save it, so you can edit it in any text editor and watch the "
                                  "results here. See docs/plan-format.md for the format."));
  empty_->setAlignment(Qt::AlignCenter);
  layout->addWidget(empty_);

  tabs_ = new QTabWidget(central);
  layout->addWidget(tabs_, 1);
  tabs_->hide();

  // Summary.
  summary_page_ = new QWidget(tabs_);
  auto* form = new QFormLayout(summary_page_);
  summary_title_ = make_label(summary_page_);
  QFont big = summary_title_->font();
  big.setPointSizeF(big.pointSizeF() * 1.3);
  big.setBold(true);
  summary_title_->setFont(big);
  form->addRow(summary_title_);
  summary_units_ = make_label(summary_page_);
  form->addRow(summary_units_);
  summary_value_ = make_label(summary_page_);
  QFont hero = summary_value_->font();
  hero.setPointSizeF(hero.pointSizeF() * 2.2);
  hero.setBold(true);
  summary_value_->setFont(hero);
  summary_value_note_ = make_label(summary_page_);
  auto* value_box = new QWidget(summary_page_);
  auto* value_layout = new QVBoxLayout(value_box);
  value_layout->setContentsMargins(0, 0, 0, 0);
  value_layout->setSpacing(2);
  value_layout->addWidget(summary_value_);
  value_layout->addWidget(summary_value_note_);
  form->addRow(tr("Ending value"), value_box);
  summary_tax_ = make_label(summary_page_);
  form->addRow(tr("Lifetime tax"), summary_tax_);
  summary_funded_ = make_label(summary_page_);
  form->addRow(tr("Spending"), summary_funded_);
  summary_balances_ = make_label(summary_page_);
  form->addRow(tr("Ending balances"), summary_balances_);
  summary_notes_ = make_label(summary_page_);
  form->addRow(tr("Notes"), summary_notes_);
  tabs_->addTab(summary_page_, tr("Summary"));

  // Charts.
  charts_page_ = new QWidget(tabs_);
  auto* charts_layout = new QVBoxLayout(charts_page_);
  charts_layout->setContentsMargins(0, 0, 0, 0);
  charts_tabs_ = new QTabWidget(charts_page_);
  charts_layout->addWidget(charts_tabs_, 1);

  // Sub-tab 1: Balances & Tax (default, keeps existing charts visible first).
  auto* bal_tax_page = new QWidget(charts_tabs_);
  auto* bal_tax_layout = new QVBoxLayout(bal_tax_page);
  balances_chart_ = new StackedBarChart(bal_tax_page);
  tax_chart_ = new StackedBarChart(bal_tax_page);
  charts_note_ = make_label(bal_tax_page);
  bal_tax_layout->addWidget(balances_chart_, 3);
  bal_tax_layout->addWidget(tax_chart_, 2);
  bal_tax_layout->addWidget(charts_note_);
  charts_tabs_->addTab(bal_tax_page, tr("Balances & Tax"));

  // Sub-tab 2: MAGI vs. IRMAA Brackets.
  auto* magi_page = new QWidget(charts_tabs_);
  auto* magi_layout = new QVBoxLayout(magi_page);
  auto* magi_bar = new QHBoxLayout();
  magi_bar->addStretch(1);
  auto* magi_export = new QPushButton(tr("Export PNG…"), magi_page);
  connect(magi_export, &QPushButton::clicked, this, [this] {
    export_chart_png(QStringLiteral("magi-irmaa.png"),
                     [this](const QString& path) { return magi_irmaa_chart_->export_png(path); });
  });
  magi_bar->addWidget(magi_export);
  magi_layout->addLayout(magi_bar);
  magi_irmaa_chart_ = new MagiIrmaaChart(magi_page);
  magi_irmaa_note_ = make_label(magi_page);
  magi_layout->addWidget(magi_irmaa_chart_, 1);
  magi_layout->addWidget(magi_irmaa_note_);
  charts_tabs_->addTab(magi_page, tr("MAGI & IRMAA"));

  // Sub-tab 3: Scenario Comparison (variant overlays & milestone annotations).
  auto* sc_page = new QWidget(charts_tabs_);
  auto* sc_layout = new QVBoxLayout(sc_page);
  auto* sc_bar = new QHBoxLayout();
  sc_bar->addWidget(new QLabel(tr("Metric:"), sc_page));
  compare_metric_picker_ = new QComboBox(sc_page);
  compare_metric_picker_->addItem(comparison_metric_label(ComparisonMetric::EndingWealth),
                                  static_cast<int>(ComparisonMetric::EndingWealth));
  compare_metric_picker_->addItem(comparison_metric_label(ComparisonMetric::CumulativeTax),
                                  static_cast<int>(ComparisonMetric::CumulativeTax));
  compare_metric_picker_->addItem(comparison_metric_label(ComparisonMetric::AnnualMagi),
                                  static_cast<int>(ComparisonMetric::AnnualMagi));
  compare_metric_picker_->addItem(comparison_metric_label(ComparisonMetric::SpendingCashFlow),
                                  static_cast<int>(ComparisonMetric::SpendingCashFlow));
  connect(compare_metric_picker_, qOverload<int>(&QComboBox::currentIndexChanged), this,
          [this] { fill_scenario_compare(); });
  sc_bar->addWidget(compare_metric_picker_);

  compare_annotations_toggle_ = new QCheckBox(tr("Show annotations"), sc_page);
  compare_annotations_toggle_->setChecked(true);
  connect(compare_annotations_toggle_, &QCheckBox::toggled, this,
          [this](bool on) { scenario_compare_chart_->set_show_annotations(on); });
  sc_bar->addWidget(compare_annotations_toggle_);
  sc_bar->addStretch(1);

  auto* sc_export = new QPushButton(tr("Export PNG…"), sc_page);
  connect(sc_export, &QPushButton::clicked, this, [this] {
    export_chart_png(QStringLiteral("scenario-comparison.png"),
                     [this](const QString& path) { return scenario_compare_chart_->export_png(path); });
  });
  sc_bar->addWidget(sc_export);
  sc_layout->addLayout(sc_bar);

  variant_toggles_bar_ = new QWidget(sc_page);
  variant_toggles_layout_ = new QHBoxLayout(variant_toggles_bar_);
  variant_toggles_layout_->setContentsMargins(0, 0, 0, 0);
  variant_toggles_layout_->setSpacing(10);
  sc_layout->addWidget(variant_toggles_bar_);

  scenario_compare_chart_ = new ScenarioCompareChart(sc_page);
  scenario_compare_note_ = make_label(sc_page);
  sc_layout->addWidget(scenario_compare_chart_, 1);
  sc_layout->addWidget(scenario_compare_note_);
  charts_tabs_->addTab(sc_page, tr("Scenario Comparison"));

  tabs_->addTab(charts_page_, tr("Charts"));

  // Year by year.
  years_sorted_ = new QSortFilterProxyModel(this);
  years_sorted_->setSourceModel(&years_);
  tabs_->addTab(make_table(tabs_, years_sorted_), tr("Year by year"));

  // Strategies compared.
  compare_sorted_ = new QSortFilterProxyModel(this);
  compare_sorted_->setSourceModel(&compare_);
  compare_page_ = make_table(tabs_, compare_sorted_);
  tabs_->addTab(compare_page_, tr("Strategies compared"));

  // Strategy search.
  search_page_ = new QWidget(tabs_);
  auto* search_layout = new QVBoxLayout(search_page_);
  search_toggle_ = new QCheckBox(tr("Search strategies: run the base plan with every combination of conversion and "
                                    "withdrawal settings, now and on each save"),
                                 search_page_);
  search_layout->addWidget(search_toggle_);
  search_summary_ = make_label(search_page_);
  search_layout->addWidget(search_summary_);
  search_sorted_ = new QSortFilterProxyModel(this);
  search_sorted_->setSourceModel(&search_model_);
  search_view_ = make_table(search_page_, search_sorted_);
  search_layout->addWidget(search_view_, 1);
  tabs_->addTab(search_page_, tr("Strategy search"));
  connect(search_toggle_, &QCheckBox::toggled, this, [this](bool on) {
    session_.set_search(on);
    fill_search();
  });
  fill_search();

  // Stress test.
  stress_page_ = new QWidget(tabs_);
  auto* stress_layout = new QVBoxLayout(stress_page_);
  stress_toggle_ = new QCheckBox(tr("Stress test: run every plan on sequences of returns from US market history, "
                                    "now and on each save"),
                                 stress_page_);
  stress_layout->addWidget(stress_toggle_);
  auto* stress_controls = new QHBoxLayout;
  stress_controls->addWidget(new QLabel(tr("Stocks"), stress_page_));
  stress_stocks_ = new QSpinBox(stress_page_);
  stress_stocks_->setRange(0, 100);
  stress_stocks_->setSingleStep(5);
  stress_stocks_->setValue(60);
  stress_stocks_->setSuffix(QStringLiteral("%"));
  stress_stocks_->setToolTip(tr("The traditional and Roth accounts' share in the S&P 500; the rest is in 10-year "
                                "Treasuries, rebalanced every year"));
  stress_controls->addWidget(stress_stocks_);
  stress_controls->addSpacing(12);
  stress_controls->addWidget(new QLabel(tr("Sequences"), stress_page_));
  stress_method_ = new QComboBox(stress_page_);
  stress_method_->addItem(tr("Every historical window"));
  stress_method_->addItem(tr("Years drawn at random"));
  stress_method_->setToolTip(tr("Every run of consecutive years as long as the plan, or runs of years drawn at "
                                "random from the whole history (a bootstrap)"));
  stress_controls->addWidget(stress_method_);
  stress_controls->addSpacing(12);
  stress_controls->addWidget(new QLabel(tr("Runs"), stress_page_));
  stress_runs_ = new QSpinBox(stress_page_);
  stress_runs_->setRange(10, 100000);
  stress_runs_->setSingleStep(100);
  stress_runs_->setValue(1000);
  stress_controls->addWidget(stress_runs_);
  stress_controls->addWidget(new QLabel(tr("Seed"), stress_page_));
  stress_seed_ = new QSpinBox(stress_page_);
  stress_seed_->setRange(1, std::numeric_limits<int>::max());
  stress_seed_->setValue(1);
  stress_seed_->setToolTip(tr("The same seed draws the same years on every computer"));
  stress_controls->addWidget(stress_seed_);
  stress_controls->addStretch(1);
  stress_layout->addLayout(stress_controls);
  stress_summary_ = make_label(stress_page_);
  stress_layout->addWidget(stress_summary_);
  stress_chart_ = new RangeChart(stress_page_);
  stress_layout->addWidget(stress_chart_, 2);
  stress_sorted_ = new QSortFilterProxyModel(this);
  stress_sorted_->setSourceModel(&stress_model_);
  stress_view_ = make_table(stress_page_, stress_sorted_);
  stress_layout->addWidget(stress_view_, 1);
  tabs_->addTab(stress_page_, tr("Stress test"));
  for (QSpinBox* spin : {stress_stocks_, stress_runs_, stress_seed_}) {
    spin->setKeyboardTracking(false);  // run once the number is typed, not on every digit
    connect(spin, qOverload<int>(&QSpinBox::valueChanged), this, [this] { apply_stress(); });
  }
  connect(stress_method_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { apply_stress(); });
  connect(stress_toggle_, &QCheckBox::toggled, this, [this] { apply_stress(); });
  apply_stress();

  setCentralWidget(central);

  // The plan editor, beside the results so a change shows as it runs.
  editor_dock_ = new QDockWidget(tr("Edit plan"), this);
  editor_dock_->setObjectName(QStringLiteral("editor_dock"));
  editor_dock_->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
  editor_ = new PlanEditor(editor_dock_);
  editor_dock_->setWidget(editor_);
  addDockWidget(Qt::RightDockWidgetArea, editor_dock_);
  resizeDocks({editor_dock_}, {420}, Qt::Horizontal);
  auto* toggle_editor = editor_dock_->toggleViewAction();
  toggle_editor->setText(tr("Edit plan"));
  toggle_editor->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
  edit_menu->addSeparator();
  edit_menu->addAction(toggle_editor);
  bar->addSeparator();
  bar->addAction(toggle_editor);
  connect(editor_, &PlanEditor::undo_changed, this, [this, undo, redo] {
    undo->setEnabled(editor_->can_undo());
    redo->setEnabled(editor_->can_redo());
  });
  connect(editor_, &PlanEditor::dirty_changed, this, [this, revert](bool dirty) {
    revert->setEnabled(dirty);
    update_window_title();
  });
  status_ = new QLabel(this);
  statusBar()->addWidget(status_, 1);
  busy_ = new QProgressBar(this);
  busy_->setRange(0, 0);  // no measure of progress: just busy
  busy_->setMaximumWidth(120);
  busy_->hide();
  statusBar()->addPermanentWidget(busy_);

  connect(&session_, &PlanSession::started, this, [this] {
    QString text = tr("Running");
    if (session_.search()) text += tr(", searching strategies");
    if (session_.stress()) text += tr(", stress testing");
    status_->setText(text + QStringLiteral("…"));
    busy_->show();
  });
  connect(&session_, &PlanSession::finished, this, [this](std::shared_ptr<const SessionResult> r) { finished(std::move(r)); });
  connect(&session_, &PlanSession::failed, this, [this](const QString& m) { failed(m); });
}

void MainWindow::open(const QString& path) {
  QSettings().setValue(QStringLiteral("last_plan"), QFileInfo(path).absoluteFilePath());
  if (session_.rules_dir().isEmpty()) {
    failed(tr("No rules folder found. Choose one with File > Rules folder… (the rules/ folder of RetireTier)."));
  }
  session_.open(path);
  editor_->load(session_.path());
  update_window_title();
}

void MainWindow::update_window_title() {
  if (session_.path().isEmpty()) {
    setWindowTitle(QStringLiteral("RetireTier"));
    return;
  }
  const QString name = QFileInfo(session_.path()).fileName();
  setWindowTitle(editor_ && editor_->is_dirty() ? QStringLiteral("%1* — RetireTier").arg(name)
                                                : QStringLiteral("%1 — RetireTier").arg(name));
}

void MainWindow::save_as() {
  if (session_.path().isEmpty()) return;
  const QString path = QFileDialog::getSaveFileName(this, tr("Save plan as"), session_.path(), tr("Plan files (*.json)"));
  if (path.isEmpty()) return;
  if (editor_->save_as(path)) open(path);
}

void MainWindow::closeEvent(QCloseEvent* event) {
  if (!confirm_unsaved()) {
    event->ignore();
    return;
  }
  QMainWindow::closeEvent(event);
}

bool MainWindow::confirm_unsaved() {
  if (!editor_ || !editor_->is_dirty()) return true;
  const auto choice = QMessageBox::question(
      this, tr("Unsaved changes"),
      tr("You have uncommitted edits in the plan editor. Save them before leaving this plan?"),
      QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
  if (choice == QMessageBox::Cancel) return false;
  if (choice == QMessageBox::Save) return editor_->commit_pending();
  editor_->revert_pending();
  return true;
}

void MainWindow::choose_file() {
  const QString start = QFileInfo(QSettings().value(QStringLiteral("last_plan")).toString()).absolutePath();
  const QString path = QFileDialog::getOpenFileName(this, tr("Open plan"), start, tr("Plan files (*.json)"));
  if (path.isEmpty()) return;
  if (!confirm_unsaved()) return;
  open(path);
}

void MainWindow::choose_rules() {
  const QString dir = QFileDialog::getExistingDirectory(this, tr("Rules folder"), session_.rules_dir());
  if (dir.isEmpty()) return;
  QSettings().setValue(QStringLiteral("rules_dir"), dir);
  session_.set_rules_dir(dir);
}

bool MainWindow::showing_real() const {
  return result_ && !result_->real.empty() && units_picker_->currentIndex() == 1;
}

const std::vector<PlanResult>& MainWindow::shown_results() const {
  return showing_real() ? result_->real : result_->nominal;
}

void MainWindow::finished(std::shared_ptr<const SessionResult> result) {
  const QString keep_plan = plan_picker_->currentText();
  const bool keep_real = units_picker_->currentIndex() == 1;
  result_ = std::move(result);
  busy_->hide();
  editor_->load(session_.path());  // picks up saves from other editors
  error_->hide();
  empty_->hide();
  tabs_->show();

  {
    const QSignalBlocker block_plans(plan_picker_);
    const QSignalBlocker block_units(units_picker_);
    plan_picker_->clear();
    for (const auto& np : result_->plans) plan_picker_->addItem(QString::fromStdString(np.name));
    const int at = plan_picker_->findText(keep_plan);
    plan_picker_->setCurrentIndex(at >= 0 ? at : 0);
    plan_picker_->setEnabled(result_->plans.size() > 1);
    units_picker_->clear();
    units_picker_->addItem(tr("Nominal"));
    if (result_->inflation) {
      units_picker_->addItem(tr("%1 dollars (%2 inflation taken out)")
                                 .arg(result_->plans.front().plan.start_year)
                                 .arg(percent(*result_->inflation)));
      units_picker_->setCurrentIndex(keep_real ? 1 : 0);
    }
    units_picker_->setEnabled(result_->inflation.has_value());
    units_picker_->setToolTip(result_->inflation ? tr("Start-year dollars divide each year by the plan's inflation")
                                                 : tr("Set \"inflation\" in the plan to see start-year dollars"));
  }
  tabs_->setTabEnabled(tabs_->indexOf(compare_page_), result_->plans.size() > 1);
  show_selection();
  const auto n = result_->plans.size();
  QString ran = n == 1 ? tr("Ran 1 plan") : tr("Ran %1 plans").arg(n);
  if (result_->search) ran += tr(", %1 strategies").arg(result_->search->combinations);
  if (result_->stress) ran += tr(", %1 stress runs").arg(result_->stress->result.sequences.size());
  status_->setText(tr("%4 in %1 ms at %2. Rules: %3")
                       .arg(result_->milliseconds)
                       .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")))
                       .arg(QDir::toNativeSeparators(session_.rules_dir()))
                       .arg(ran));
}

void MainWindow::failed(const QString& message) {
  busy_->hide();
  if (!session_.path().isEmpty()) editor_->load(session_.path());
  error_->setText(result_ ? tr("The plan could not run: %1\nShowing the last results that ran.").arg(message)
                          : tr("The plan could not run: %1").arg(message));
  error_->show();
  status_->setText(tr("Error at %1").arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss"))));
}

void MainWindow::show_selection() {
  if (!result_) return;
  const auto& results = shown_results();
  const int i = std::max(0, plan_picker_->currentIndex());
  const auto& np = result_->plans.at(static_cast<std::size_t>(i));
  const auto& r = results.at(static_cast<std::size_t>(i));
  years_.set_plan(np.plan, r);
  compare_.set_plans(result_->plans, results);
  fill_summary(np.plan, r);
  fill_charts(np.plan, r);
  fill_search();
  fill_stress();
}

void MainWindow::set_returns_file(const QString& path) {
  returns_file_ = path;
  apply_stress();
}

void MainWindow::apply_stress() {
  const bool bootstrap = stress_method_->currentIndex() == 1;
  stress_runs_->setEnabled(bootstrap);
  stress_seed_->setEnabled(bootstrap);
  if (stress_toggle_->isChecked()) {
    StressOptions o;
    o.returns_file = returns_file_;
    o.spec.stock_share = Decimal::from_units(stress_stocks_->value(), 2);
    o.spec.method = bootstrap ? StressSpec::Method::Bootstrap : StressSpec::Method::Historical;
    o.spec.runs = stress_runs_->value();
    o.spec.seed = static_cast<std::uint64_t>(stress_seed_->value());
    session_.set_stress(std::move(o));
  } else {
    session_.set_stress(std::nullopt);
  }
  fill_stress();
}

void MainWindow::fill_stress() {
  // Only a result run with the settings now shown; a rerun is on its way otherwise.
  const SessionStress* s = result_ && result_->stress && stress_toggle_->isChecked() ? &*result_->stress : nullptr;
  if (s) {
    const bool bootstrap = stress_method_->currentIndex() == 1;
    const auto& spec = s->spec;
    if (spec.stock_share != Decimal::from_units(stress_stocks_->value(), 2) ||
        (spec.method == StressSpec::Method::Bootstrap) != bootstrap ||
        (bootstrap && (spec.runs != stress_runs_->value() ||
                       spec.seed != static_cast<std::uint64_t>(stress_seed_->value())))) {
      s = nullptr;
    }
  }
  stress_model_.set_result(s ? &s->result : nullptr, s ? &s->summary : nullptr);
  if (!s) {
    stress_chart_->clear();
    if (!stress_toggle_->isChecked()) {
      stress_summary_->setText(tr("Turn the stress test on to run every plan in the file on real sequences of market "
                                  "returns since 1928 and see how often each runs out of money and how wide its "
                                  "outcomes are. See docs/stress-test.md."));
    } else if (result_ && !result_->stress_error.isEmpty() && !session_.running()) {
      stress_summary_->setText(tr("The stress test could not run: %1").arg(result_->stress_error));
    } else {
      stress_summary_->setText(tr("Stress testing…"));
    }
    return;
  }
  const auto& spec = s->spec;
  const int start = result_->plans.front().plan.start_year;
  const int end = result_->plans.front().plan.end_year;
  const auto runs = s->result.sequences.size();
  QString text = spec.method == StressSpec::Method::Historical
                     ? tr("%1 historical runs of %2 years: every window in %3–%4.")
                           .arg(runs)
                           .arg(end - start + 1)
                           .arg(s->history_first)
                           .arg(s->history_last)
                     : tr("%1 runs of %2 years drawn at random from %3–%4 (seed %5).")
                           .arg(runs)
                           .arg(end - start + 1)
                           .arg(s->history_first)
                           .arg(s->history_last)
                           .arg(spec.seed);
  text += tr(" %1 stocks, the rest 10-year Treasuries; cash earns T-bill returns. Returns are made real, then put "
             "on %2 inflation (%3). Ending values are after tax, in %4 dollars.")
              .arg(percent(spec.stock_share), percent(spec.inflation),
                   s->plan_inflation ? tr("the plan's") : tr("the plan sets none, so 2.5% is assumed"))
              .arg(start);
  QStringList shorts;
  for (std::size_t i = 0; i < s->summary.size(); ++i) {
    const auto& p = s->summary[i];
    if (p.short_runs.empty()) continue;
    QStringList labels;
    for (std::size_t n = 0; n < p.short_runs.size() && n < 5; ++n) {
      labels << QString::fromStdString(s->result.sequences.at(p.short_runs[n]).label);
    }
    if (p.short_runs.size() > 5) labels << tr("%1 more").arg(p.short_runs.size() - 5);
    shorts << tr("%1 runs short in %2 of %3 (%4).")
                  .arg(QString::fromStdString(p.name))
                  .arg(p.short_runs.size())
                  .arg(p.runs)
                  .arg(labels.join(QStringLiteral(", ")));
  }
  if (shorts.isEmpty()) {
    text += s->summary.size() == 1 ? tr(" The plan never runs short of money.")
                                   : tr(" No plan runs short of money.");
  } else {
    text += QLatin1Char(' ') + shorts.join(QLatin1Char(' '));
  }
  text += tr(" Past returns, not a forecast.");
  stress_summary_->setText(text);

  std::vector<RangeRow> rows;
  for (const auto& p : s->summary) {
    rows.push_back({QString::fromStdString(p.name), p.p10.cents(), p.p25.cents(), p.p50.cents(), p.p75.cents(),
                    p.p90.cents(), tr("Funded in %1 of runs").arg(share(p.funded, p.runs))});
  }
  stress_chart_->set_data(tr("Ending value after tax across %1 runs (%2 dollars)").arg(runs).arg(start), std::move(rows));
}

void MainWindow::fill_charts(const Plan& plan, const PlanResult& r) {
  std::vector<int> years;
  ChartSeries trad{tr("Traditional"), 0, {}}, roth{tr("Roth"), 1, {}}, brokerage{tr("Brokerage"), 2, {}},
      cash{tr("Cash"), 3, {}};
  ChartSeries federal{tr("Federal"), 0, {}}, state{tr("State"), 1, {}}, irmaa{tr("IRMAA"), 2, {}};
  for (const auto& y : r.years) {
    years.push_back(y.year);
    Money t, ro;
    for (const auto& p : y.people) {
      t += p.traditional_end;
      ro += p.roth_end;
    }
    trad.cents.push_back(t.cents());
    roth.cents.push_back(ro.cents());
    brokerage.cents.push_back(y.brokerage_end.cents());
    cash.cents.push_back(y.cash_end.cents());
    federal.cents.push_back(y.federal.total_federal_tax().cents());
    state.cents.push_back(y.state ? y.state->tax.cents() : 0);
    irmaa.cents.push_back(y.irmaa_surcharge.cents());
  }
  std::vector<ChartSeries> balances{trad, roth};
  if (plan.brokerage) balances.push_back(brokerage);
  if (plan.spending) balances.push_back(cash);
  const QString units = showing_real() ? tr(" (%1 dollars)").arg(plan.start_year) : QString();
  balances_chart_->set_data(tr("Balances at the end of each year") + units, years, std::move(balances));
  tax_chart_->set_data(tr("Tax each year") + units, years, {federal, state, irmaa});
  charts_note_->setText(r.irmaa_unknown ? tr("IRMAA is unknown in some years (no MAGI on record) and shows as $0 "
                                             "there. Hover a year for its figures; the year-by-year tab has them all.")
                                        : tr("Hover a year for its figures; the year-by-year tab has them all."));

  // MAGI vs. IRMAA Brackets chart.
  const int plan_idx = std::max(0, plan_picker_->currentIndex());
  const PlanResult& nom = result_->nominal.at(static_cast<std::size_t>(plan_idx));
  const std::optional<Decimal> real_inf = showing_real() ? result_->inflation : std::nullopt;
  auto magi_rows = build_magi_irmaa_data(plan, nom, r, session_.rules_dir(), real_inf);
  magi_irmaa_chart_->set_data(tr("Annual MAGI vs. IRMAA brackets") + units, std::move(magi_rows));
  QString magi_note = tr("Dashed lines show IRMAA cliff thresholds for each year's filing status. "
                         "Hover any year for MAGI, lookback or Form SSA-44 tier, headroom, and annual surcharge.");
  if (r.irmaa_unknown) {
    magi_note += tr(" Years with missing lookback MAGI are marked with a dashed ring.");
  }
  magi_irmaa_note_->setText(magi_note);

  // Scenario Comparison chart.
  rebuild_variant_toggles();
  fill_scenario_compare();
}

void MainWindow::rebuild_variant_toggles() {
  if (!result_) return;
  // Preserve prior check states by plan name.
  std::map<QString, bool> prior;
  for (const QCheckBox* cb : variant_toggles_) {
    prior[cb->text()] = cb->isChecked();
  }
  while (QLayoutItem* item = variant_toggles_layout_->takeAt(0)) {
    delete item->widget();
    delete item;
  }
  variant_toggles_.clear();

  const bool multi = result_->plans.size() > 1;
  variant_toggles_bar_->setVisible(multi);
  if (!multi) return;

  variant_toggles_layout_->addWidget(new QLabel(tr("Scenarios:"), variant_toggles_bar_));
  for (std::size_t i = 0; i < result_->plans.size(); ++i) {
    const QString name = QString::fromStdString(result_->plans[i].name);
    auto* cb = new QCheckBox(name, variant_toggles_bar_);
    const auto it = prior.find(name);
    cb->setChecked(it == prior.end() ? true : it->second);
    const int idx = static_cast<int>(i);
    connect(cb, &QCheckBox::toggled, this,
            [this, idx](bool checked) { scenario_compare_chart_->set_series_visible(idx, checked); });
    variant_toggles_layout_->addWidget(cb);
    variant_toggles_.push_back(cb);
  }
  variant_toggles_layout_->addStretch(1);
}

void MainWindow::fill_scenario_compare() {
  if (!result_ || result_->plans.empty()) return;
  const auto& results = shown_results();
  const auto metric = static_cast<ComparisonMetric>(compare_metric_picker_->currentData().toInt());
  const Plan& base_plan = result_->plans.front().plan;
  const PlanResult& base_res = results.front();

  std::vector<int> years;
  years.reserve(base_res.years.size());
  for (const auto& y : base_res.years) years.push_back(y.year);

  auto series = build_scenario_series(result_->plans, results, metric);
  for (std::size_t i = 0; i < series.size() && i < variant_toggles_.size(); ++i) {
    series[i].visible = variant_toggles_[i]->isChecked();
  }
  // Annotate milestones from the currently selected plan (or base plan).
  const int sel_idx = std::clamp(plan_picker_->currentIndex(), 0, static_cast<int>(result_->plans.size()) - 1);
  auto milestones = extract_plan_milestones(result_->plans[static_cast<std::size_t>(sel_idx)].plan,
                                            results[static_cast<std::size_t>(sel_idx)]);

  const QString units = showing_real() ? tr(" (%1 dollars)").arg(base_plan.start_year) : QString();
  scenario_compare_chart_->set_data(comparison_metric_label(metric) + units, std::move(years), std::move(series),
                                    std::move(milestones));
  scenario_compare_chart_->set_show_annotations(compare_annotations_toggle_->isChecked());
  scenario_compare_note_->setText(
      result_->plans.size() > 1
          ? tr("Comparing base plan and %1 scenario variant(s). Milestone pills show events from the selected plan; "
               "hover any year for values and deltas vs. base.")
                .arg(result_->plans.size() - 1)
          : tr("Showing base plan trajectory with life and tax milestone annotations. Add variants in Edit plan to "
               "overlay scenarios side by side."));
}

void MainWindow::export_chart_png(const QString& suggested_name, const std::function<bool(const QString&)>& saver) {
  const QString dir = session_.path().isEmpty() ? QDir::homePath() : QFileInfo(session_.path()).absolutePath();
  const QString dest = QFileDialog::getSaveFileName(this, tr("Export chart as PNG"),
                                                    QDir(dir).filePath(suggested_name),
                                                    tr("PNG images (*.png)"));
  if (dest.isEmpty()) return;
  if (saver(dest)) {
    statusBar()->showMessage(tr("Exported chart to %1").arg(QFileInfo(dest).fileName()), 5000);
  } else {
    QMessageBox::warning(this, tr("Export failed"), tr("Could not write %1.").arg(dest));
  }
}

void MainWindow::fill_search() {
  const bool real = showing_real();
  const SearchResult* r = !result_ ? nullptr : real && result_->search_real ? &*result_->search_real
                                              : result_->search ? &*result_->search : nullptr;
  search_model_.set_result(r);
  if (!r) {
    search_summary_->setText(search_toggle_->isChecked()
                                 ? tr("Searching…")
                                 : tr("Turn the search on to rank every combination of conversion fill rate and "
                                      "window, IRMAA and premium-tax-credit caps, withdrawal limits and withdrawal "
                                      "order by what is left at the end. See docs/strategy-search.md."));
    return;
  }
  const auto& best = r->runs.front();
  const QString measure = r->after_tax ? tr("the value after tax at the end") : tr("the total of the ending balances");
  const QString units = real ? tr("in %1 dollars").arg(result_->plans.front().plan.start_year) : tr("in nominal dollars");
  QString text = tr("Tried %1 combinations: %2 different results, ranked by %3, %4. Best: %5, %6.")
                     .arg(r->combinations)
                     .arg(r->runs.size())
                     .arg(measure, units, QString::fromStdString(best.strategy.label()), dollars(best.value));
  if (r->as_written_rank == 1) {
    text += tr(" The plan as written is already the best.");
  } else if (r->as_written_rank > 0) {
    text += tr(" The plan as written ranks %1 of %2").arg(r->as_written_rank).arg(r->runs.size());
    if (best.unfunded == Money{} && r->as_written.unfunded == Money{}) {
      text += tr(", %1 behind the best.").arg(dollars(best.value - r->as_written.value));
    } else {
      text += QLatin1Char('.');
    }
  }
  if (result_->plans.size() > 1) text += tr(" Searched the base plan; its variants are not used.");
  text += tr(" Best only under the plan's assumptions (returns, inflation, tax law).");
  search_summary_->setText(text);
}

void MainWindow::fill_summary(const Plan& plan, const PlanResult& r) {
  const bool real = showing_real();
  summary_title_->setText(QStringLiteral("%1 · %2–%3 · %4")
                              .arg(QString::fromStdString(result_->plans.at(static_cast<std::size_t>(std::max(0, plan_picker_->currentIndex()))).name))
                              .arg(plan.start_year)
                              .arg(plan.end_year)
                              .arg(QString::fromStdString(status_key(plan.filing.status))));
  summary_units_->setText(real ? tr("In %1 dollars: each year divided by %2 inflation a year since %1.")
                                     .arg(plan.start_year)
                                     .arg(percent(*result_->inflation))
                               : tr("In nominal dollars: each year's own."));
  summary_value_->setText(dollars(ending_value(r)));
  summary_value_note_->setText(
      r.ending_after_tax
          ? tr("After tax at the end of %1: traditional money counted after %2 tax.")
                .arg(plan.end_year)
                .arg(percent(*plan.ending_traditional_tax_rate))
          : tr("The total of the balances at the end of %1. Set ending_traditional_tax_rate to value them after tax.")
                .arg(plan.end_year));
  summary_tax_->setText(tr("%1 (federal %2, state %3, IRMAA %4)")
                            .arg(dollars(r.total), dollars(r.total_federal), dollars(r.total_state), dollars(r.total_irmaa)));
  if (!plan.spending) {
    summary_funded_->setText(tr("No spending in the plan: taxes are reported, not paid from the accounts."));
  } else if (r.total_unfunded == Money{}) {
    summary_funded_->setText(tr("Fully funded: every year's spending and tax is paid."));
  } else {
    int first = 0;
    for (const auto& y : r.years) {
      if (y.unfunded > Money{}) {
        first = y.year;
        break;
      }
    }
    summary_funded_->setText(tr("Short by %1 in all, from %2.").arg(dollars(r.total_unfunded)).arg(first));
  }
  QString balances = tr("traditional %1, Roth %2").arg(dollars(r.ending_traditional), dollars(r.ending_roth));
  if (plan.spending) balances += tr(", cash %1").arg(dollars(r.ending_cash));
  if (plan.brokerage) balances += tr(", brokerage %1").arg(dollars(r.ending_brokerage));
  summary_balances_->setText(balances);
  QStringList notes;
  if (r.irmaa_unknown) notes << tr("IRMAA is unknown for years with no MAGI on record; add magi_history.");
  if (r.any_projected_rules) notes << tr("Some years use projected rules (see the year-by-year notes and rules_growth).");
  if (r.total_premium_tax_credit > Money{}) {
    notes << tr("Marketplace: premiums less the credit %1, premium tax credit %2.")
                 .arg(dollars(r.total_health_premiums), dollars(r.total_premium_tax_credit));
  }
  if (real) notes << tr("The year-by-year notes quote nominal amounts.");
  summary_notes_->setText(notes.isEmpty() ? tr("None.") : notes.join(QLatin1Char('\n')));
}

}  // namespace retiretier::app
