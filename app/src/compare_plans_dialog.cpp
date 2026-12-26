#include "compare_plans_dialog.hpp"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <nlohmann/json.hpp>

#include "retiretier/best_plan_report.hpp"

namespace retiretier::app {

namespace {

QLabel* text_label(const QString& name, QWidget* parent) {
  auto* l = new QLabel(parent);
  l->setObjectName(name);
  l->setWordWrap(true);
  l->setTextFormat(Qt::PlainText);
  l->setTextInteractionFlags(Qt::TextSelectableByMouse);
  return l;
}

}  // namespace

ComparePlansDialog::ComparePlansDialog(const PlanLibrary& library, const QStringList& ticked, Hooks hooks, QWidget* parent)
    : QDialog(parent), hooks_(std::move(hooks)), entries_(library.plans()) {
  setObjectName(QStringLiteral("compare_plans_dialog"));
  setWindowTitle(tr("Compare Plans"));
  setModal(true);
  resize(1040, 680);
  auto* layout = new QVBoxLayout(this);
  auto* split = new QSplitter(Qt::Horizontal, this);
  split->setChildrenCollapsible(false);
  layout->addWidget(split, 1);

  auto* left = new QWidget(split);
  auto* left_layout = new QVBoxLayout(left);
  left_layout->setContentsMargins(0, 0, 8, 0);
  left_layout->addWidget(new QLabel(tr("Tick the plans to compare:"), left));
  list_ = new QListWidget(left);
  list_->setObjectName(QStringLiteral("compare_plans_list"));
  for (const PlanEntry& e : entries_) {
    auto* item = new QListWidgetItem(e.encrypted ? tr("%1 (encrypted)").arg(e.title) : e.title, list_);
    item->setData(Qt::UserRole, e.path);
    item->setToolTip(QDir::toNativeSeparators(e.path));
    item->setFlags(e.readable ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable : Qt::NoItemFlags);
    item->setCheckState(Qt::Unchecked);
  }
  left_layout->addWidget(list_, 1);
  variants_ = new QCheckBox(tr("Include their variants"), left);
  variants_->setToolTip(tr("Show each plan's variants too, next to the plan they belong to."));
  left_layout->addWidget(variants_);

  auto* right = new QWidget(split);
  auto* right_layout = new QVBoxLayout(right);
  right_layout->setContentsMargins(8, 0, 0, 0);
  message_ = text_label(QStringLiteral("compare_plans_message"), right);
  summary_ = text_label(QStringLiteral("compare_plans_summary"), right);
  QFont bold = summary_->font();
  bold.setBold(true);
  summary_->setFont(bold);
  cautions_ = text_label(QStringLiteral("compare_plans_cautions"), right);
  differences_ = new QCheckBox(tr("Show only what differs"), right);
  differences_->setObjectName(QStringLiteral("compare_plans_differences"));
  differences_->setToolTip(tr("Leave out the lines that are the same for every plan."));
  table_ = new QTableWidget(right);
  table_->setObjectName(QStringLiteral("compare_plans_table"));
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setSelectionMode(QAbstractItemView::ContiguousSelection);
  table_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  table_->setWordWrap(true);
  table_->horizontalHeader()->setSectionsClickable(false);
  table_->horizontalHeader()->setHighlightSections(false);
  table_->verticalHeader()->setSectionsClickable(false);
  table_->verticalHeader()->setHighlightSections(false);
  table_->verticalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  for (QWidget* w : std::initializer_list<QWidget*>{message_, summary_, cautions_, differences_}) right_layout->addWidget(w);
  right_layout->addWidget(table_, 1);
  right_layout->addStretch(0);
  split->setSizes({250, 790});
  split->setStretchFactor(1, 1);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  buttons->button(QDialogButtonBox::Close)->setToolTip(tr("Go back to the plan on show."));
  buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget(buttons);

  // Wrapped text needs its rows to follow the columns' widths.
  connect(table_->horizontalHeader(), &QHeaderView::sectionResized, table_, &QTableWidget::resizeRowsToContents, Qt::QueuedConnection);
  for (const QString& path : ticked) tick(path);
  connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) { changed(item); });
  connect(variants_, &QCheckBox::toggled, this, [this] { show_table(); });
  connect(differences_, &QCheckBox::toggled, this, [this] { show_table(); });
  connect(&watcher_, &QFutureWatcher<void>::finished, this, [this] { finished(); });
  show_table();
  // Once the window is up: an encrypted plan can need its passphrase.
  QMetaObject::invokeMethod(this, [this] { next(); }, Qt::QueuedConnection);
}

ComparePlansDialog::~ComparePlansDialog() {
  watcher_.disconnect(this);
  watcher_.waitForFinished();
  for (const auto& p : passphrases_) p->clear();
}

void ComparePlansDialog::done(int result) {
  // Nothing stays on show, or runs on, after it closes.
  closed_ = true;
  comparison_.reset();
  loaded_.clear();
  table_->clear();
  table_->setRowCount(0);
  table_->setColumnCount(0);
  summary_->clear();
  cautions_->clear();
  QDialog::done(result);
}

bool ComparePlansDialog::tick(const QString& path, bool on) {
  for (int i = 0; i < list_->count(); ++i) {
    auto* item = list_->item(i);
    if (item->data(Qt::UserRole).toString() != path || !(item->flags() & Qt::ItemIsUserCheckable)) continue;
    item->setCheckState(on ? Qt::Checked : Qt::Unchecked);
    return true;
  }
  return false;
}

void ComparePlansDialog::changed(QListWidgetItem* item) {
  // Ticking again tries again a plan that couldn't be read.
  const QString path = item->data(Qt::UserRole).toString();
  if (const auto it = loaded_.constFind(path); it != loaded_.constEnd() && !(*it)->error.isEmpty()) loaded_.erase(it);
  // Not from inside the click: it can ask for a passphrase.
  QMetaObject::invokeMethod(this, [this] { next(); }, Qt::QueuedConnection);
}

void ComparePlansDialog::next() {
  if (closed_ || running()) return;
  for (std::size_t i = 0; i < entries_.size(); ++i) {
    auto* item = list_->item(static_cast<int>(i));
    const QString path = entries_[i].path;
    if (item->checkState() != Qt::Checked || loaded_.contains(path)) continue;
    if (entries_[i].encrypted && !passphrases_.contains(path)) {
      auto passphrase = hooks_.unlock(path, this);
      if (closed_) return;
      if (!passphrase) {
        const QSignalBlocker quiet(list_);
        item->setCheckState(Qt::Unchecked);
        continue;
      }
      passphrases_.insert(path, std::make_shared<SecureBuffer>(std::move(*passphrase)));
    }
    job_ = std::make_shared<Loaded>();
    job_path_ = path;
    auto work = [out = job_, path, title = entries_[i].title.toStdString(), rules_dir = hooks_.rules_dir,
                 passphrase = passphrases_.take(path)] {
      try {
        bool encrypted = false;
        SecureBuffer text = read_plan_file(QFile::encodeName(path).toStdString(), passphrase.get(), &encrypted);
        const nlohmann::json doc = parse_plan_json(text, encrypted);
        text.clear();
        RulesCache rules(QFile::encodeName(rules_dir).toStdString());
        const auto plans = plans_from_json(doc);
        for (std::size_t k = 0; k < plans.size(); ++k) {
          out->plans.push_back({k == 0 ? title : title + ": " + plans[k].name, plans[k].plan, run_plan(plans[k].plan, rules)});
        }
      } catch (const std::exception& e) {
        out->plans.clear();
        out->error = QString::fromUtf8(e.what());
      }
      if (passphrase) passphrase->clear();
    };
    watcher_.setFuture(QtConcurrent::run(std::move(work)));
    message_->setText(tr("Running %1…").arg(entries_[i].title));
    message_->show();
    return;
  }
  show_table();
  emit updated();
}

void ComparePlansDialog::finished() {
  if (!job_ || closed_) return;
  loaded_.insert(job_path_, std::move(job_));
  job_.reset();
  for (const PlanEntry& e : entries_) {
    if (e.path == job_path_ && e.encrypted && hooks_.shows_encrypted) hooks_.shows_encrypted();
  }
  next();
}

void ComparePlansDialog::show_table() {
  if (closed_) return;
  comparison_.reset();
  std::vector<ComparedPlan> plans;
  QStringList problems;
  int ticked = 0;
  for (std::size_t i = 0; i < entries_.size(); ++i) {
    if (list_->item(static_cast<int>(i))->checkState() != Qt::Checked) continue;
    ++ticked;
    const auto it = loaded_.constFind(entries_[i].path);
    if (it == loaded_.constEnd()) continue;
    if (!(*it)->error.isEmpty()) problems << tr("%1 can't be compared: %2").arg(entries_[i].title, (*it)->error);
    const auto& all = (*it)->plans;
    const std::size_t count = variants_->isChecked() ? all.size() : std::min<std::size_t>(all.size(), 1);
    plans.insert(plans.end(), all.begin(), all.begin() + static_cast<std::ptrdiff_t>(count));
  }
  if (plans.size() >= 2) {
    try {
      comparison_ = compare_plans(plans);
    } catch (const std::exception& e) {
      problems << tr("They can't be compared: %1.").arg(QString::fromUtf8(e.what()));
    }
  } else if (problems.isEmpty()) {
    problems << (ticked == 0 && entries_.size() < 2
                     ? tr("Comparing needs two plans or more. Duplicate one in My Plans, or make another.")
                     : tr("Tick two plans or more. Each shows what it leaves, what it assumes and where they differ. The "
                          "files aren't changed."));
  }
  message_->setText(problems.join(QLatin1Char('\n')));
  message_->setVisible(!problems.isEmpty());

  const bool have = comparison_.has_value();
  for (QWidget* w : std::initializer_list<QWidget*>{summary_, differences_, table_}) w->setVisible(have);
  cautions_->setVisible(have && !comparison_->cautions.empty());
  table_->clear();
  table_->setRowCount(0);
  table_->setColumnCount(0);
  if (!have) return;
  const PlanComparison& c = *comparison_;

  if (c.best) {
    const std::size_t b = *c.best;
    std::optional<std::size_t> second;
    for (std::size_t i = 0; i < plans.size(); ++i) {
      if (i == b) continue;
      if (!second || c.unfunded[i] < c.unfunded[*second] || (c.unfunded[i] == c.unfunded[*second] && c.left[i] > c.left[*second])) second = i;
    }
    const QString name = QString::fromStdString(plans[b].label), other = QString::fromStdString(plans[*second].label);
    const auto amount = [](Money m) { return QString::fromStdString(dollar_text(m)); };
    summary_->setText(c.unfunded[b] < c.unfunded[*second]
                          ? tr("%1 covers %2 more of its spending than %3, the next best.").arg(name, amount(c.unfunded[*second] - c.unfunded[b]), other)
                          : tr("%1 leaves the most at the end of %2: %3 more than %4%5.")
                                .arg(name).arg(c.last_year).arg(amount(c.left[b] - c.left[*second]), other,
                                                                plans.size() > 2 ? tr(", the next best") : QString()));
  } else {
    summary_->setText(tr("No plan is clearly ahead."));
  }
  QStringList cautions;
  for (const auto& line : c.cautions) cautions << QStringLiteral("• ") + QString::fromStdString(line);
  cautions_->setText(cautions.join(QLatin1Char('\n')));

  table_->setColumnCount(static_cast<int>(plans.size()));
  for (std::size_t i = 0; i < plans.size(); ++i) {
    const QString name = QString::fromStdString(plans[i].label);
    auto* item = new QTableWidgetItem(c.best == i ? QStringLiteral("★ ") + name : name);
    item->setToolTip(name);
    table_->setHorizontalHeaderItem(static_cast<int>(i), item);
  }
  const auto heading = [&](const QString& text) {
    const int r = table_->rowCount();
    table_->insertRow(r);
    table_->setVerticalHeaderItem(r, new QTableWidgetItem(QString()));
    auto* item = new QTableWidgetItem(text);
    item->setFont(summary_->font());
    item->setFlags(Qt::ItemIsEnabled);
    table_->setItem(r, 0, item);
    if (plans.size() > 1) table_->setSpan(r, 0, 1, static_cast<int>(plans.size()));
  };
  const auto fill = [&](const std::vector<ComparisonRow>& rows, bool amounts) {
    for (const ComparisonRow& row : rows) {
      if (differences_->isChecked() && !row.differs) continue;
      const int r = table_->rowCount();
      table_->insertRow(r);
      table_->setVerticalHeaderItem(r, new QTableWidgetItem(QString::fromStdString(row.label)));
      for (std::size_t i = 0; i < row.cells.size(); ++i) {
        auto* item = new QTableWidgetItem(QString::fromStdString(row.cells[i]));
        item->setData(Qt::TextAlignmentRole, static_cast<int>((amounts ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter));
        if (!amounts && row.differs) item->setFont(summary_->font());
        table_->setItem(r, static_cast<int>(i), item);
      }
    }
  };
  const QString years = c.first_year == c.last_year ? QString::number(c.first_year) : tr("%1 to %2").arg(c.first_year).arg(c.last_year);
  heading(tr("What comes of it, %1, in %2").arg(years, c.real ? tr("%1 dollars").arg(c.first_year) : tr("dollars of each year")));
  fill(c.results, true);
  heading(tr("What each plan has (differences in bold)"));
  fill(c.inputs, false);
  table_->horizontalHeader()->setDefaultSectionSize(200);
  table_->horizontalHeader()->setSectionResizeMode(plans.size() <= 3 ? QHeaderView::Stretch : QHeaderView::Interactive);
  table_->resizeRowsToContents();
}

}  // namespace retiretier::app
