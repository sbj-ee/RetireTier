#include "main_window.hpp"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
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
  resize(1100, 720);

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

  // Year by year.
  years_sorted_ = new QSortFilterProxyModel(this);
  years_sorted_->setSourceModel(&years_);
  tabs_->addTab(make_table(tabs_, years_sorted_), tr("Year by year"));

  // Strategies compared.
  compare_sorted_ = new QSortFilterProxyModel(this);
  compare_sorted_->setSourceModel(&compare_);
  compare_page_ = make_table(tabs_, compare_sorted_);
  tabs_->addTab(compare_page_, tr("Strategies compared"));

  setCentralWidget(central);
  status_ = new QLabel(this);
  statusBar()->addWidget(status_, 1);

  connect(&session_, &PlanSession::started, this, [this] { status_->setText(tr("Running…")); });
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
  status_->setText((n == 1 ? tr("Ran 1 plan in %1 ms at %2. Rules: %3") : tr("Ran %4 plans in %1 ms at %2. Rules: %3"))
                       .arg(result_->milliseconds)
                       .arg(QTime::currentTime().toString(QStringLiteral("HH:mm:ss")))
                       .arg(QDir::toNativeSeparators(session_.rules_dir()))
                       .arg(n));
}

void MainWindow::failed(const QString& message) {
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
