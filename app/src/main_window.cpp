#include "main_window.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDockWidget>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QProgressBar>
#include <QSettings>
#include <QSortFilterProxyModel>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableView>
#include <QTime>
#include <QToolBar>
#include <QVBoxLayout>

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

MainWindow::MainWindow(const QString& rules_dir, QWidget* parent) : QMainWindow(parent), session_(rules_dir) {
  setWindowTitle(QStringLiteral("RetireTier"));
  resize(1280, 780);

#ifndef Q_OS_MACOS
  // Some Linux desktops advertise a global menu they never show; keep it in the window.
  menuBar()->setNativeMenuBar(false);
#endif
  auto* file = menuBar()->addMenu(tr("&File"));
  auto* open_action = file->addAction(tr("&Open plan…"), this, [this] { choose_file(); });
  open_action->setShortcut(QKeySequence::Open);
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
  balances_chart_ = new StackedBarChart(charts_page_);
  tax_chart_ = new StackedBarChart(charts_page_);
  charts_note_ = make_label(charts_page_);
  charts_layout->addWidget(balances_chart_, 3);
  charts_layout->addWidget(tax_chart_, 2);
  charts_layout->addWidget(charts_note_);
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

  setCentralWidget(central);

  // The plan editor, beside the results so a change shows as it runs.
  editor_dock_ = new QDockWidget(tr("Edit plan"), this);
  editor_dock_->setObjectName(QStringLiteral("editor_dock"));
  editor_dock_->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
  editor_ = new PlanEditor(editor_dock_);
  editor_dock_->setWidget(editor_);
  addDockWidget(Qt::RightDockWidgetArea, editor_dock_);
  resizeDocks({editor_dock_}, {380}, Qt::Horizontal);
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
  status_ = new QLabel(this);
  statusBar()->addWidget(status_, 1);
  busy_ = new QProgressBar(this);
  busy_->setRange(0, 0);  // no measure of progress: just busy
  busy_->setMaximumWidth(120);
  busy_->hide();
  statusBar()->addPermanentWidget(busy_);

  connect(&session_, &PlanSession::started, this, [this] {
    status_->setText(session_.search() ? tr("Running and searching strategies…") : tr("Running…"));
    busy_->show();
  });
  connect(&session_, &PlanSession::finished, this, [this](std::shared_ptr<const SessionResult> r) { finished(std::move(r)); });
  connect(&session_, &PlanSession::failed, this, [this](const QString& m) { failed(m); });
}

void MainWindow::open(const QString& path) {
  setWindowTitle(QStringLiteral("%1 — RetireTier").arg(QFileInfo(path).fileName()));
  QSettings().setValue(QStringLiteral("last_plan"), QFileInfo(path).absoluteFilePath());
  if (session_.rules_dir().isEmpty()) {
    failed(tr("No rules folder found. Choose one with File > Rules folder… (the rules/ folder of RetireTier)."));
  }
  session_.open(path);
  editor_->load(session_.path());
}

void MainWindow::choose_file() {
  const QString start = QFileInfo(QSettings().value(QStringLiteral("last_plan")).toString()).absolutePath();
  const QString path = QFileDialog::getOpenFileName(this, tr("Open plan"), start, tr("Plan files (*.json)"));
  if (!path.isEmpty()) open(path);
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
  if (result_->search) ran += tr(" and %1 strategies").arg(result_->search->combinations);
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
