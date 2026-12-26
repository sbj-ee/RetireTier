#include "plan_library_dialog.hpp"

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

namespace retiretier::app {

namespace {
enum Column { Star, Name, People, Years, Changed, Protection, Where, Columns };

// Sorts by a value other than the text shown (a date, a star).
class SortedItem : public QTableWidgetItem {
 public:
  SortedItem(const QString& text, const QVariant& key) : QTableWidgetItem(text) { setData(Qt::UserRole + 1, key); }
  bool operator<(const QTableWidgetItem& other) const override {
    const QVariant a = data(Qt::UserRole + 1), b = other.data(Qt::UserRole + 1);
    return a.toLongLong() < b.toLongLong();
  }
};
}  // namespace

PlanLibraryDialog::PlanLibraryDialog(PlanLibrary& library, const QString& current, bool current_fixed,
                                     bool plain_copies, QWidget* parent)
    : QDialog(parent), library_(library), current_(current), current_fixed_(current_fixed), plain_copies_(plain_copies) {
  setObjectName(QStringLiteral("plan_library_dialog"));
  setWindowTitle(tr("My Plans"));
  setModal(true);
  resize(920, 560);
  auto* layout = new QVBoxLayout(this);

  auto* top = new QHBoxLayout();
  search_ = new QLineEdit(this);
  search_->setPlaceholderText(tr("Search by name, person or year"));
  search_->setClearButtonEnabled(true);
  search_->setToolTip(tr("Show only the plans that match."));
  top->addWidget(search_, 1);
  archived_ = new QCheckBox(tr("Show archived"), this);
  archived_->setToolTip(tr("Show the plans you have archived instead."));
  top->addWidget(archived_);
  layout->addLayout(top);

  table_ = new QTableWidget(0, Columns, this);
  table_->setHorizontalHeaderLabels(
      {QStringLiteral("★"), tr("Plan"), tr("People"), tr("Years"), tr("Changed"), tr("Protection"), tr("Where")});
  table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  table_->setSelectionMode(QAbstractItemView::SingleSelection);
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setAlternatingRowColors(true);
  table_->setShowGrid(false);
  table_->verticalHeader()->setVisible(false);
  table_->verticalHeader()->setDefaultSectionSize(30);
  table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  table_->horizontalHeader()->setSectionResizeMode(Name, QHeaderView::Stretch);
  // Long names and places are cut short, so the plan's name keeps its room.
  for (const auto& [column, width] : {std::pair{People, 180}, std::pair{Where, 130}}) {
    table_->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Interactive);
    table_->setColumnWidth(column, width);
  }
  table_->horizontalHeader()->setHighlightSections(false);
  layout->addWidget(table_, 1);

  empty_ = new QLabel(this);
  empty_->setAlignment(Qt::AlignCenter);
  empty_->setWordWrap(true);
  empty_->hide();
  layout->addWidget(empty_, 1);
  message_ = new QLabel(this);
  message_->setWordWrap(true);
  message_->hide();
  layout->addWidget(message_);

  const auto button = [this](const QString& text, const QString& tip) {
    auto* b = new QPushButton(text, this);
    b->setToolTip(tip);
    b->setAutoDefault(false);
    return b;
  };
  auto* actions = new QHBoxLayout();
  open_ = button(tr("Open"), tr("Open the selected plan."));
  open_->setDefault(true);
  rename_ = button(tr("Rename…"), tr("Give the plan's file another name."));
  duplicate_ = button(tr("Duplicate"), tr("Make a copy in your plans folder, to change freely."));
  favorite_ = button(tr("Favorite"), tr("Keep the plan at the top of the list."));
  archive_ = button(tr("Archive"), tr("Move the plan to the Archive folder, out of this list."));
  delete_ = button(tr("Delete…"), tr("Move the plan to the system's trash."));
  compare_ = button(tr("Compare…"), tr("See the plan side by side with others."));
  compare_->setObjectName(QStringLiteral("library_compare"));
  for (QPushButton* b : {open_, compare_, rename_, duplicate_, favorite_, archive_, delete_}) actions->addWidget(b);
  actions->addStretch(1);
  layout->addLayout(actions);

  auto* bottom = new QHBoxLayout();
  auto* fresh = button(tr("New plan…"), tr("Answer a few questions to make a plan."));
  auto* browse = button(tr("Open a file…"), tr("Open a plan file from another folder."));
  bottom->addWidget(fresh);
  bottom->addWidget(browse);
  folder_ = new QLabel(this);
  folder_->setProperty("mutedNote", true);
  folder_->setWordWrap(true);
  bottom->addWidget(folder_, 1);
  auto* change = button(tr("Change folder…"), tr("Keep plans in another folder. Plans already saved are not moved."));
  auto* close_button = button(tr("Close"), tr("Go back to the plan on show."));
  bottom->addWidget(change);
  bottom->addWidget(close_button);
  layout->addLayout(bottom);

  connect(search_, &QLineEdit::textChanged, this, [this] { filter(); });
  connect(archived_, &QCheckBox::toggled, this, [this] {
    message_->hide();
    reload();
  });
  connect(table_, &QTableWidget::itemSelectionChanged, this, [this] { update_buttons(); });
  connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int, int) { open_selected(); });
  connect(open_, &QPushButton::clicked, this, [this] { open_selected(); });
  connect(rename_, &QPushButton::clicked, this, [this] {
    const PlanEntry* e = entry();
    if (!e) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Rename plan"), tr("Name:"), QLineEdit::Normal, e->title, &ok);
    if (ok) rename_selected(name);
  });
  connect(compare_, &QPushButton::clicked, this, [this] {
    wants_compare_ = selected();
    if (!wants_compare_.isEmpty()) accept();
  });
  connect(duplicate_, &QPushButton::clicked, this, [this] { duplicate_selected(); });
  connect(favorite_, &QPushButton::clicked, this, [this] { toggle_favorite(); });
  connect(archive_, &QPushButton::clicked, this, [this] { archive_selected(); });
  connect(delete_, &QPushButton::clicked, this, [this] {
    const PlanEntry* e = entry();
    if (!e) return;
    if (!e->in_library) {  // kept elsewhere: only its place in this list
      library_.forget(e->path);
      reload();
      return;
    }
    if (QMessageBox::question(this, tr("Delete plan"), tr("Move \"%1\" and its snapshots to the trash?").arg(e->title)) ==
        QMessageBox::Yes) {
      trash_selected();
    }
  });
  connect(fresh, &QPushButton::clicked, this, [this] {
    wants_new_ = true;
    accept();
  });
  connect(browse, &QPushButton::clicked, this, [this] {
    wants_browse_ = true;
    accept();
  });
  connect(change, &QPushButton::clicked, this, [this] {
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Plans folder"), library_.folder());
    if (dir.isEmpty()) return;
    library_.set_folder(dir);
    reload();
  });
  connect(close_button, &QPushButton::clicked, this, &QDialog::reject);
  reload(current_);
  table_->setFocus();
}

void PlanLibraryDialog::reload(const QString& keep) {
  const QString want = keep.isEmpty() ? selected() : keep;
  const bool old = archived_->isChecked();
  entries_ = old ? library_.archived() : library_.plans();
  table_->setSortingEnabled(false);
  table_->setRowCount(static_cast<int>(entries_.size()));
  const QLocale locale;
  for (int row = 0; row < table_->rowCount(); ++row) {
    const PlanEntry& e = entries_[static_cast<std::size_t>(row)];
    const auto put = [&](int column, QTableWidgetItem* item) {
      item->setData(Qt::UserRole, row);
      item->setToolTip(QDir::toNativeSeparators(e.path));
      table_->setItem(row, column, item);
    };
    put(Star, new SortedItem(e.favorite ? QStringLiteral("★") : QString(), e.favorite ? 1 : 0));
    auto* name = new QTableWidgetItem(e.path == current_ ? tr("%1 (open)").arg(e.title) : e.title);
    if (e.path == current_) {
      QFont bold = name->font();
      bold.setBold(true);
      name->setFont(bold);
    }
    put(Name, name);
    put(People, new QTableWidgetItem(e.encrypted ? tr("Hidden until unlocked") : e.people));
    put(Years, new QTableWidgetItem(e.years));
    put(Changed, new SortedItem(locale.toString(e.changed, QLocale::ShortFormat), e.changed.toMSecsSinceEpoch()));
    put(Protection, new QTableWidgetItem(!e.readable    ? tr("Can't be read")
                                         : e.encrypted ? tr("Encrypted")
                                                       : tr("None")));
    put(Where, new QTableWidgetItem(old              ? tr("Archive")
                                    : e.in_library ? tr("My plans")
                                                   : QFileInfo(e.path).absoluteDir().dirName()));
  }
  table_->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);  // the library's order until a header is clicked
  table_->setSortingEnabled(true);
  folder_->setText(tr("Plans folder: %1").arg(QDir::toNativeSeparators(library_.folder())));
  if (!select(want) && table_->rowCount() > 0) table_->selectRow(0);
  filter();
}

void PlanLibraryDialog::filter() {
  const QStringList words = search_->text().split(QLatin1Char(' '), Qt::SkipEmptyParts);
  int shown = 0;
  for (int row = 0; row < table_->rowCount(); ++row) {
    QString text;
    for (int c = Name; c < Columns; ++c) text += table_->item(row, c)->text() + QLatin1Char('\n');
    const bool match = std::all_of(words.begin(), words.end(),
                                   [&](const QString& w) { return text.contains(w, Qt::CaseInsensitive); });
    table_->setRowHidden(row, !match);
    if (match) ++shown;
  }
  // Never act on a plan the search has hidden.
  const int at = table_->currentRow();
  if (at >= 0 && table_->isRowHidden(at)) {
    table_->clearSelection();
    table_->setCurrentCell(-1, -1);
  }
  empty_->setText(!entries_.empty()        ? tr("No plan matches \"%1\".").arg(search_->text())
                  : archived_->isChecked() ? tr("No archived plans.")
                                           : tr("No plans yet. Make one with New plan, or open a file you have."));
  empty_->setVisible(shown == 0);
  table_->setVisible(shown > 0);
  update_buttons();
}

const PlanEntry* PlanLibraryDialog::entry() const {
  const auto rows = table_->selectionModel()->selectedRows();
  if (rows.isEmpty() || table_->isRowHidden(rows.first().row())) return nullptr;
  const auto i = static_cast<std::size_t>(table_->item(rows.first().row(), Name)->data(Qt::UserRole).toInt());
  return i < entries_.size() ? &entries_[i] : nullptr;
}

QString PlanLibraryDialog::selected() const {
  const PlanEntry* e = entry();
  return e ? e->path : QString();
}

bool PlanLibraryDialog::select(const QString& path) {
  for (int row = 0; row < table_->rowCount(); ++row) {
    const auto i = static_cast<std::size_t>(table_->item(row, Name)->data(Qt::UserRole).toInt());
    if (entries_[i].path != path) continue;
    table_->selectRow(row);
    return true;
  }
  return false;
}

void PlanLibraryDialog::update_buttons() {
  const PlanEntry* e = entry();
  const bool open_now = e && e->path == current_;
  const bool old = archived_->isChecked();
  open_->setEnabled(e != nullptr);
  compare_->setEnabled(e && e->readable && !old);
  rename_->setEnabled(e && !(open_now && current_fixed_));
  rename_->setToolTip(open_now && current_fixed_ ? tr("This plan is open and locked, or has unsaved edits. Unlock or save it first.")
                                                 : tr("Give the plan's file another name."));
  duplicate_->setEnabled(e && (e->encrypted || plain_copies_));
  favorite_->setEnabled(e && !old);
  favorite_->setText(e && e->favorite ? tr("Unfavorite") : tr("Favorite"));
  archive_->setEnabled(e && e->in_library && !open_now);
  archive_->setText(old ? tr("Restore") : tr("Archive"));
  archive_->setToolTip(old ? tr("Move the plan back to your plans.")
                       : open_now ? tr("This plan is open. Open another one first.")
                                  : tr("Move the plan to the Archive folder, out of this list."));
  delete_->setEnabled(e && !open_now);
  const bool elsewhere = e && !e->in_library;
  delete_->setText(elsewhere ? tr("Remove from list") : tr("Delete…"));
  delete_->setToolTip(open_now    ? tr("This plan is open. Open another one first.")
                      : elsewhere ? tr("Stop listing this plan. Its file stays where it is.")
                                  : tr("Move the plan to the system's trash."));
}

void PlanLibraryDialog::open_selected() {
  const QString path = selected();
  if (path.isEmpty()) return;
  chosen_ = path;
  accept();
}

void PlanLibraryDialog::say(const QString& text, bool error) {
  message_->setText(text);
  message_->setObjectName(error ? QStringLiteral("error") : QStringLiteral("library_message"));
  message_->style()->unpolish(message_);
  message_->style()->polish(message_);
  message_->show();
}

bool PlanLibraryDialog::rename_selected(const QString& name) {
  const QString from = selected();
  if (from.isEmpty() || (from == current_ && current_fixed_)) return false;
  QString error;
  const QString to = library_.rename(from, name, &error);
  if (to.isEmpty()) {
    say(error, true);
    return false;
  }
  if (to != from) {
    if (from == current_) current_ = to;
    emit moved(from, to);
  }
  reload(to);
  say(tr("Renamed to \"%1\".").arg(QFileInfo(to).completeBaseName()));
  return true;
}

bool PlanLibraryDialog::duplicate_selected() {
  const PlanEntry* e = entry();
  if (!e || (!e->encrypted && !plain_copies_)) return false;
  QString error;
  const QString to = library_.duplicate(e->path, &error);
  if (to.isEmpty()) {
    say(error, true);
    return false;
  }
  if (archived_->isChecked()) {
    say(tr("Copied to your plans as \"%1\".").arg(QFileInfo(to).completeBaseName()));
  } else {
    reload(to);
    say(tr("Made \"%1\".").arg(QFileInfo(to).completeBaseName()));
  }
  return true;
}

bool PlanLibraryDialog::archive_selected() {
  const QString from = selected();
  if (from.isEmpty() || from == current_) return false;
  const bool old = archived_->isChecked();
  QString error;
  const QString to = old ? library_.restore(from, &error) : library_.archive(from, &error);
  if (to.isEmpty()) {
    say(error, true);
    return false;
  }
  emit moved(from, to);
  reload();
  const QString name = QFileInfo(to).completeBaseName();
  say(old ? tr("\"%1\" is back in your plans.").arg(name)
          : tr("Archived \"%1\". Show archived lists it.").arg(name));
  return true;
}

bool PlanLibraryDialog::trash_selected() {
  const PlanEntry* e = entry();
  if (!e || !e->in_library || e->path == current_) return false;
  const QString title = e->title;
  QString error;
  if (!library_.trash(e->path, &error)) {
    say(error, true);
    return false;
  }
  reload();
  say(error.isEmpty() ? tr("Moved \"%1\" to the trash.").arg(title) : error, !error.isEmpty());
  return true;
}

void PlanLibraryDialog::toggle_favorite() {
  const PlanEntry* e = entry();
  if (!e) return;
  library_.set_favorite(e->path, !e->favorite);
  reload(e->path);
}

}  // namespace retiretier::app
