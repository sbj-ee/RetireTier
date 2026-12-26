#include "claiming_page.hpp"

#include <QComboBox>
#include <QEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <algorithm>
#include <array>
#include <thread>

#include "format.hpp"

namespace retiretier::app {

namespace {

// The HTML report's scale, least to most; dark mode reverses it.
constexpr std::array<const char*, 7> kScale = {"#cce3fd", "#9dc8f7", "#6aabf1", "#338ced", "#2370cd", "#1757ac", "#0e3d7e"};

QString name_of(const PlanPerson& p) { return QString::fromStdString(p.name); }

QString age_text(const AgeYM& a) {
  if (a.months == 0) return QString::number(a.years);
  return (a.months == 1 ? ClaimingPage::tr("%1 and %2 month") : ClaimingPage::tr("%1 and %2 months")).arg(a.years).arg(a.months);
}

QString short_age(const AgeYM& a) {
  return a.months == 0 ? QString::number(a.years) : ClaimingPage::tr("%1y %2m").arg(a.years).arg(a.months);
}

// What a box holds besides its text.
constexpr int kLabel = Qt::UserRole, kYours = Qt::UserRole + 1;

// What is left, less any spending the plan couldn't cover.
Money net(const ClaimingRun& r, std::size_t h) { return r.value[h] - r.unfunded[h]; }

QString thousands(Money m) {
  const auto cents = m.cents();
  const auto k = (cents + (cents < 0 ? -50000 : 50000)) / 100000;
  return QLocale().toString(qlonglong(k));
}

// Outlines the chosen box: the usual highlight would hide its color.
class OutlineDelegate : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    QStyleOptionViewItem plain(option);
    plain.state &= ~(QStyle::State_Selected | QStyle::State_HasFocus | QStyle::State_MouseOver);
    QStyledItemDelegate::paint(painter, plain, index);
    if (!(option.state & QStyle::State_Selected)) return;
    painter->save();
    painter->setPen(QPen(QColor(QStringLiteral("#f59e0b")), 3));
    painter->drawRect(option.rect.adjusted(1, 1, -2, -2));
    painter->restore();
  }
};

QLabel* text_label(QWidget* parent) {
  auto* l = new QLabel(parent);
  l->setWordWrap(true);
  l->setTextFormat(Qt::PlainText);
  l->setTextInteractionFlags(Qt::TextSelectableByMouse);
  return l;
}

}  // namespace

ClaimingPage::ClaimingPage(Hooks hooks, QWidget* parent) : QWidget(parent), hooks_(std::move(hooks)) {
  auto* layout = new QVBoxLayout(this);
  status_ = text_label(this);
  status_->setObjectName(QStringLiteral("claiming_status"));
  layout->addWidget(status_);

  auto* row = new QHBoxLayout;
  run_ = new QPushButton(this);
  run_->setObjectName(QStringLiteral("claiming_run"));
  run_->setMinimumSize(190, 38);
  row->addWidget(run_);
  year_label_ = new QLabel(tr("Measured at the end of"), this);
  year_ = new QComboBox(this);
  year_->setObjectName(QStringLiteral("claiming_year"));
  year_->setToolTip(tr("Claiming later pays off with a longer life. An earlier year shows what each choice leaves if the "
                       "plan ended then."));
  year_label_->setBuddy(year_);
  row->addSpacing(12);
  row->addWidget(year_label_);
  row->addWidget(year_);
  row->addStretch(1);
  layout->addLayout(row);

  auto* scroll = new QScrollArea(this);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  results_ = new QWidget(scroll);
  auto* column = new QVBoxLayout(results_);
  column->setContentsMargins(0, 0, 0, 0);
  key_ = text_label(results_);
  column->addWidget(key_);
  make_grid(survivor_, QStringLiteral("claiming_survivor"), results_);
  make_grid(own_, QStringLiteral("claiming_own"), results_);
  column->addWidget(survivor_.box);
  column->addWidget(own_.box);
  column->addStretch(1);
  scroll->setWidget(results_);
  // The tab's own background shows through.
  scroll->viewport()->setAutoFillBackground(false);
  results_->setAutoFillBackground(false);
  layout->addWidget(scroll, 1);

  connect(run_, &QPushButton::clicked, this, [this] { start(); });
  connect(year_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { show_result(); });
  connect(&watcher_, &QFutureWatcher<void>::finished, this, [this] { done(); });
  refresh();
}

ClaimingPage::~ClaimingPage() {
  watcher_.disconnect(this);
  watcher_.waitForFinished();
}

void ClaimingPage::make_grid(Grid& g, const QString& name, QWidget* parent) {
  g.box = new QWidget(parent);
  auto* layout = new QVBoxLayout(g.box);
  layout->setContentsMargins(0, 8, 0, 12);
  g.title = text_label(g.box);
  QFont bold = g.title->font();
  bold.setBold(true);
  bold.setPointSizeF(bold.pointSizeF() * 1.15);
  g.title->setFont(bold);
  g.axes = text_label(g.box);
  g.summary = text_label(g.box);
  g.summary->setObjectName(name + QStringLiteral("_summary"));
  g.table = new QTableWidget(g.box);
  g.table->setObjectName(name);
  g.table->setItemDelegate(new OutlineDelegate(g.table));
  g.table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  g.table->setSelectionMode(QAbstractItemView::SingleSelection);
  g.table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  g.table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  g.table->horizontalHeader()->setSectionsClickable(false);
  g.table->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  g.table->horizontalHeader()->setDefaultSectionSize(84);
  g.table->verticalHeader()->setSectionsClickable(false);
  g.table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
  g.table->verticalHeader()->setDefaultSectionSize(30);
  g.table->verticalHeader()->setDefaultAlignment(Qt::AlignCenter);
  g.detail = text_label(g.box);
  g.detail->setObjectName(name + QStringLiteral("_detail"));
  for (QWidget* w : std::initializer_list<QWidget*>{g.title, g.summary, g.axes, g.table, g.detail}) layout->addWidget(w);
  g.save = new QPushButton(tr("Save as a variant"), g.box);
  g.save->setObjectName(name + QStringLiteral("_save"));
  g.save->setMinimumSize(150, 38);
  layout->addWidget(g.save, 0, Qt::AlignLeft);
  connect(g.table, &QTableWidget::currentCellChanged, this, [this, &g] { choose(g); });
  connect(g.save, &QPushButton::clicked, this, [this, &g] { save(g); });
}

void ClaimingPage::choose(Grid& g) {
  const auto* item = g.table->currentItem();
  g.label = item ? item->data(kLabel).toString() : QString();
  g.detail->setText(item ? item->toolTip() : tr("Choose a box to see what is behind it."));
  const bool yours = item && item->data(kYours).toBool();
  g.save->setEnabled(item && !yours);
  g.save->setToolTip(yours ? tr("These are the ages your plan already has.")
                           : tr("Add the chosen ages to your plan file as a variant, to see year by year next to your own "
                                "plan. Your plan itself doesn't change."));
}

void ClaimingPage::save(Grid& g) {
  const auto found = found_;  // saving can bring new results
  const int row = g.table->currentRow(), column = g.table->currentColumn();
  if (!found || out_of_date() || row < 0 || column < 0) return;
  const bool timing = &g == &survivor_;
  const ClaimingResult& result = timing ? found->survivor->result : *found->own;
  const auto& chosen = result.runs.at(static_cast<std::size_t>(row * g.table->columnCount() + column)).ages;
  std::vector<AgeYM> ages;
  std::optional<AgeYM> survivor;
  if (timing) {
    for (const auto& p : found->plan.people) ages.push_back(*p.social_security_claim_age);
    ages[found->survivor->person] = chosen[0];
    if (chosen[1] != found->survivor->plan_age) survivor = chosen[1];
  } else {
    ages = chosen;
  }
  const QString name = hooks_.save_variant(g.label, ages, survivor);
  message_ = name.isEmpty() ? tr("It wasn't saved. Save or revert the plan's other edits first, then try again.")
                            : tr("Saved as the variant \"%1\". Pick it at the top of the window to see it year by year.").arg(name);
  refresh();
}

void ClaimingPage::set_plan(const QString& path, const Plan& base, std::optional<Decimal> inflation,
                            const QByteArray& fingerprint) {
  if (path != path_) clear();
  path_ = path;
  base_ = base;
  inflation_ = inflation;
  if (fingerprint != fingerprint_) {
    error_.clear();
    message_.clear();
  }
  fingerprint_ = fingerprint;
  refresh();
}

void ClaimingPage::clear() {
  if (running()) drop_ = true;
  path_.clear();
  base_.reset();
  inflation_.reset();
  fingerprint_.clear();
  found_.reset();
  error_.clear();
  message_.clear();
  for (Grid* g : {&survivor_, &own_}) {
    g->table->clear();
    g->table->setRowCount(0);
    g->table->setColumnCount(0);
    for (auto* l : {g->title, g->axes, g->summary, g->detail}) l->clear();
    g->label.clear();
  }
  refresh();
}

void ClaimingPage::start() {
  if (!base_ || running() || !base_->people.front().social_security_pia) return;
  error_.clear();
  message_.clear();
  drop_ = false;
  outcome_ = std::make_shared<Outcome>();
  auto job = [out = outcome_, base = *base_, inflation = inflation_, fingerprint = fingerprint_, rules_dir = hooks_.rules_dir()] {
    try {
      auto found = std::make_shared<Found>();
      found->plan = base;
      found->inflation = inflation;
      found->fingerprint = fingerprint;
      ClaimingSpec& spec = found->spec;
      std::size_t combinations = 1;
      for (std::size_t i = 0; i < base.people.size(); ++i) {
        spec.ages.push_back(open_claim_ages(base, i));
        combinations *= spec.ages.back().size();
      }
      for (int y = base.end_year; y > base.start_year && spec.horizons.size() < 5; y -= 5) spec.horizons.push_back(y);
      if (spec.horizons.empty()) spec.horizons.push_back(base.end_year);
      spec.inflation = inflation;
      spec.threads = std::max(2u, std::thread::hardware_concurrency()) - 1;  // one left for the window
      RulesCache rules(QFile::encodeName(rules_dir).toStdString());
      found->survivor = compare_survivor_ages(base, spec, rules);
      if (combinations > 1 && !(base.people.size() == 1 && found->survivor)) found->own = compare_claiming(base, spec, rules);
      out->found = std::move(found);
    } catch (const std::exception& e) {
      out->error = QString::fromUtf8(e.what());
    }
  };
  watcher_.setFuture(QtConcurrent::run(std::move(job)));
  refresh();
}

void ClaimingPage::done() {
  if (!outcome_) return;
  const Outcome out = std::move(*outcome_);
  outcome_.reset();
  if (drop_) {
    drop_ = false;
  } else if (!out.error.isEmpty()) {
    error_ = out.error;
  } else {
    const int keep = found_ ? year_->currentData().toInt() : 0;
    found_ = out.found;
    const QSignalBlocker quiet(year_);
    year_->clear();
    for (int y : found_->spec.horizons) year_->addItem(QString::number(y), y);
    year_->setCurrentIndex(std::max(0, year_->findData(keep)));
    show_result();
  }
  refresh();
  emit finished();
}

void ClaimingPage::refresh() {
  const bool on = running() && !drop_;
  const bool able = base_ && base_->people.front().social_security_pia.has_value();
  const bool any = found_ && (found_->survivor || found_->own);
  run_->setEnabled(able && !running());
  run_->setText(on ? tr("Comparing…") : found_ ? tr("Compare again") : tr("Compare claiming ages"));
  for (QWidget* w : std::initializer_list<QWidget*>{results_, year_label_, year_}) w->setVisible(any);
  results_->setEnabled(!out_of_date() && !on);
  year_->setEnabled(!out_of_date() && !on);
  QString text;
  if (!error_.isEmpty()) {
    text = tr("The comparison could not run: %1").arg(error_);
  } else if (!message_.isEmpty()) {
    text = message_;
  } else if (base_ && !able) {
    text = tr("This needs each person's full Social Security benefit (PIA) and claiming age. Add them in Edit Plan, on the "
              "People tab.");
  } else if (out_of_date()) {
    text = tr("Your plan has changed since this comparison. Compare again to bring it up to date.");
  } else if (!found_) {
    text = tr("Runs your base plan with every choice of Social Security ages still open, and shows what each leaves. For a "
              "widow or widower, it also compares when to start the survivor benefit. Everything else stays as you have it.");
  } else if (!any) {
    text = tr("There is nothing to compare: the Social Security benefits in this plan have already started.");
  }
  status_->setText(text);
  status_->setVisible(!text.isEmpty());
}

int ClaimingPage::horizon() const { return std::max(0, year_->currentIndex()); }

void ClaimingPage::show_result() {
  if (!found_) return;
  const Found& f = *found_;
  const auto& people = f.plan.people;
  key_->setText(tr("Each box is what is left at the end of %1%2, in thousands of %3. ★ marks the most and ● your plan. "
                   "A ! means some spending isn't covered; the shortfall is taken off.")
                    .arg(year_->currentText(),
                         f.plan.ending_traditional_tax_rate ? tr(", after tax") : QString(),
                         f.inflation ? tr("%1 dollars").arg(f.plan.start_year) : tr("dollars")));
  survivor_.box->setVisible(f.survivor.has_value());
  if (f.survivor) {
    const SurvivorAges& s = *f.survivor;
    const PlanPerson& p = people[s.person];
    survivor_.title->setText(tr("%1's own and survivor benefits").arg(name_of(p)));
    QString axes = tr("Rows: the age %1 claims their own benefit. Columns: the age they start the survivor benefit. Waiting "
                      "past %2 adds nothing to it.")
                       .arg(name_of(p), age_text(s.result.full_retirement_ages.at(1)));
    if (people.size() == 2) {
      const PlanPerson& o = people[1 - s.person];
      axes += QLatin1Char(' ') + tr("%1 claims at %2, as in your plan.").arg(name_of(o), age_text(*o.social_security_claim_age));
    }
    survivor_.axes->setText(axes);
    show_grid(survivor_, s.result, s.own_ages, s.survivor_ages, {*p.social_security_claim_age, s.plan_age},
              [](const ClaimingRun& r) {
                return tr("own benefit at %1, survivor benefit at %2").arg(age_text(r.ages[0]), age_text(r.ages[1]));
              });
  }
  own_.box->setVisible(f.own.has_value());
  if (f.own) {
    const bool two = people.size() == 2;
    own_.title->setText(two ? tr("When each of you claims") : tr("When %1 claims").arg(name_of(people[0])));
    own_.axes->setText(two ? tr("Rows: the age %1 claims. Columns: the age %2 claims.").arg(name_of(people[0]), name_of(people[1]))
                           : tr("Columns: the age %1 claims.").arg(name_of(people[0])));
    std::vector<AgeYM> plan_ages;
    for (const auto& p : people) plan_ages.push_back(*p.social_security_claim_age);
    show_grid(own_, *f.own, two ? f.spec.ages[0] : std::vector<AgeYM>{}, f.spec.ages.back(), plan_ages,
              [&people](const ClaimingRun& r) {
                QStringList parts;
                for (std::size_t i = 0; i < r.ages.size(); ++i) parts << tr("%1 at %2").arg(name_of(people[i]), age_text(r.ages[i]));
                return parts.join(QStringLiteral(", "));
              });
  }
}

void ClaimingPage::show_grid(Grid& grid, const ClaimingResult& result, const std::vector<AgeYM>& rows,
                             const std::vector<AgeYM>& columns, const std::vector<AgeYM>& plan_ages,
                             const std::function<QString(const ClaimingRun&)>& label) {
  const auto h = static_cast<std::size_t>(horizon());
  // The best covers all spending where any does, then leaves the most.
  const bool some_covered =
      std::any_of(result.runs.begin(), result.runs.end(), [&](const ClaimingRun& r) { return r.unfunded[h] == Money{}; });
  const ClaimingRun *best = nullptr, *yours = nullptr;
  Money low;
  for (const auto& r : result.runs) {
    if (r.ages == plan_ages) yours = &r;
    if (some_covered && r.unfunded[h] > Money{}) continue;
    if (!best || net(r, h) < low) low = net(r, h);
    if (!best || net(r, h) > net(*best, h)) best = &r;
  }
  if (yours && best && yours->unfunded[h] == best->unfunded[h] && net(*yours, h) == net(*best, h)) best = yours;
  const Money high = net(*best, h);
  const bool dark = palette().color(QPalette::Window).lightness() < 128;

  QTableWidget* t = grid.table;
  const int column_count = static_cast<int>(columns.size());
  const int row_count = std::max(1, static_cast<int>(rows.size()));
  const bool same_shape = t->rowCount() == row_count && t->columnCount() == column_count;
  int row_now = same_shape ? t->currentRow() : -1, column_now = same_shape ? t->currentColumn() : -1;
  {
    const QSignalBlocker quiet(t);
    t->clear();
    t->setRowCount(row_count);
    t->setColumnCount(column_count);
    for (int c = 0; c < column_count; ++c) t->setHorizontalHeaderItem(c, new QTableWidgetItem(short_age(columns[std::size_t(c)])));
    for (int r = 0; r < row_count; ++r) {
      t->setVerticalHeaderItem(r, new QTableWidgetItem(rows.empty() ? QString() : short_age(rows[std::size_t(r)])));
      for (int c = 0; c < column_count; ++c) {
        const ClaimingRun& run = result.runs.at(static_cast<std::size_t>(r * column_count + c));
        const bool uncovered = run.unfunded[h] > Money{};
        QString text = thousands(net(run, h));
        if (uncovered) text += QLatin1Char('!');
        if (&run == yours) text.prepend(QStringLiteral("● "));
        if (&run == best) text.prepend(QStringLiteral("★ "));
        auto* item = new QTableWidgetItem(text);
        item->setTextAlignment(Qt::AlignCenter);
        if (!uncovered) {
          const auto span = (high - low).cents();
          const int step = span <= 0 ? 6 : std::clamp(static_cast<int>(double((net(run, h) - low).cents()) / double(span) * 7), 0, 6);
          item->setBackground(QColor{QLatin1String(kScale.at(static_cast<std::size_t>(dark ? 6 - step : step)))});
          item->setForeground(QColor((dark ? step < 3 : step > 3) ? Qt::white : Qt::black));
        }
        if (&run == best || &run == yours) {
          QFont f = t->font();
          f.setBold(true);
          item->setFont(f);
        }
        if (&run == best && row_now < 0) {  // the best is chosen to begin with
          row_now = r;
          column_now = c;
        }
        QString what = label(run);
        what[0] = what[0].toUpper();
        item->setData(kLabel, what);
        item->setData(kYours, &run == yours);
        what += tr(": %1 left. Social Security received %2, tax %3.")
                    .arg(dollars(run.value[h]), dollars(run.social_security[h]), dollars(run.tax[h]));
        if (uncovered) what += QLatin1Char(' ') + tr("Spending not covered: %1.").arg(dollars(run.unfunded[h]));
        item->setToolTip(what);
        item->setData(Qt::AccessibleTextRole, what);
        t->setItem(r, c, item);
      }
    }
    t->setCurrentCell(row_now, column_now);
  }
  t->verticalHeader()->setVisible(!rows.empty());
  t->verticalHeader()->setFixedWidth(rows.empty() ? 0 : 72);
  const int frame = 2 * t->frameWidth();
  t->setFixedHeight(t->horizontalHeader()->sizeHint().height() + row_count * 30 + frame + 2);
  t->setMaximumWidth((rows.empty() ? 0 : 72) + column_count * 84 + frame + 2);
  choose(grid);

  QString summary;
  if (best == yours) {
    summary = tr("Your plan already leaves the most: %1, %2.").arg(label(*best), dollars(high));
  } else {
    summary = tr("The most is with %1: %2.").arg(label(*best), dollars(high));
    if (yours && yours->unfunded[h] > best->unfunded[h]) {
      summary += QLatin1Char(' ') + tr("Your plan (%1) leaves %2 of spending not covered.").arg(label(*yours), dollars(yours->unfunded[h]));
    } else if (yours) {
      summary += QLatin1Char(' ') + tr("That is %1 more than your plan (%2).").arg(dollars(high - net(*yours, h)), label(*yours));
    }
  }
  grid.summary->setText(summary);
}

void ClaimingPage::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::PaletteChange && year_) show_result();
}

}  // namespace retiretier::app
