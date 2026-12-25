#include "snapshots_dialog.hpp"

#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QTableWidget>
#include <QVBoxLayout>
#include <utility>

namespace retiretier::app {

SnapshotsDialog::SnapshotsDialog(const QString& plan, bool encrypted, bool copies_allowed, Action restore,
                                 Action open_copy, QWidget* parent)
    : QDialog(parent),
      plan_(plan),
      copies_allowed_(copies_allowed),
      do_restore_(std::move(restore)),
      do_copy_(std::move(open_copy)) {
  setObjectName(QStringLiteral("snapshots_dialog"));
  setWindowTitle(tr("Snapshots of %1").arg(QFileInfo(plan).completeBaseName()));
  setModal(true);
  resize(640, 460);
  auto* layout = new QVBoxLayout(this);
  auto* intro = new QLabel(tr("A snapshot is a copy of the plan as it is now, to look back at or return to."), this);
  intro->setWordWrap(true);
  layout->addWidget(intro);

  const auto button = [this](const QString& text, const QString& tip) {
    auto* b = new QPushButton(text, this);
    b->setToolTip(tip);
    b->setAutoDefault(false);
    return b;
  };
  auto* top = new QHBoxLayout();
  note_ = new QLineEdit(this);
  note_->setPlaceholderText(tr("Note, e.g. Before the Roth change"));
  note_->setMaxLength(80);
  top->addWidget(note_, 1);
  take_ = button(tr("Take snapshot"), tr("Keep a copy of the plan as it is now."));
  take_->setDefault(true);
  take_->setMinimumWidth(140);  // the default button's bold text
  top->addWidget(take_);
  layout->addLayout(top);
  if (encrypted) {
    auto* privacy = new QLabel(tr("Snapshots are encrypted like the plan, with the passphrase it has at the time. "
                                  "Notes are not: they are part of the file's name."),
                               this);
    privacy->setProperty("mutedNote", true);
    privacy->setWordWrap(true);
    layout->addWidget(privacy);
  }

  table_ = new QTableWidget(0, 2, this);
  table_->setHorizontalHeaderLabels({tr("Taken"), tr("Note")});
  table_->setSelectionBehavior(QAbstractItemView::SelectRows);
  table_->setSelectionMode(QAbstractItemView::SingleSelection);
  table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table_->setAlternatingRowColors(true);
  table_->setShowGrid(false);
  table_->verticalHeader()->setVisible(false);
  table_->verticalHeader()->setDefaultSectionSize(30);
  table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  table_->horizontalHeader()->setHighlightSections(false);
  layout->addWidget(table_, 1);
  empty_ = new QLabel(tr("No snapshots of this plan yet."), this);
  empty_->setAlignment(Qt::AlignCenter);
  layout->addWidget(empty_, 1);
  message_ = new QLabel(this);
  message_->setWordWrap(true);
  message_->hide();
  layout->addWidget(message_);

  auto* actions = new QHBoxLayout();
  restore_ = button(tr("Restore…"), tr("Return the plan to this snapshot. The plan as it is now is kept as a snapshot."));
  copy_ = button(tr("Open as a new plan"), tr("Copy the snapshot to your plans folder and open it there."));
  delete_ = button(tr("Delete…"), tr("Move the snapshot to the system's trash."));
  auto* close_button = button(tr("Close"), tr("Go back to the plan."));
  for (QPushButton* b : {restore_, copy_, delete_}) actions->addWidget(b);
  actions->addStretch(1);
  actions->addWidget(close_button);
  layout->addLayout(actions);

  connect(take_, &QPushButton::clicked, this, [this] { take(); });
  connect(table_, &QTableWidget::itemSelectionChanged, this, [this] { update_buttons(); });
  connect(restore_, &QPushButton::clicked, this, [this] {
    const Snapshot* s = selected();
    if (s && QMessageBox::question(this, tr("Restore snapshot"),
                                   tr("Return the plan to how it was on %1? The plan as it is now is kept as a snapshot.")
                                       .arg(QLocale().toString(s->when, QLocale::ShortFormat))) == QMessageBox::Yes) {
      restore_selected();
    }
  });
  connect(copy_, &QPushButton::clicked, this, [this] { copy_selected(); });
  connect(delete_, &QPushButton::clicked, this, [this] {
    const Snapshot* s = selected();
    if (s && QMessageBox::question(this, tr("Delete snapshot"),
                                   tr("Move the snapshot from %1 to the trash?")
                                       .arg(QLocale().toString(s->when, QLocale::ShortFormat))) == QMessageBox::Yes) {
      trash_selected();
    }
  });
  connect(close_button, &QPushButton::clicked, this, &QDialog::reject);
  reload();
  if (!copies_allowed_) {
    say(tr("Your privacy preferences allow only encrypted files, and this plan isn't encrypted. Save it encrypted to "
           "take snapshots."));
  }
}

void SnapshotsDialog::reload() {
  snapshots_ = list_snapshots(plan_);
  table_->setRowCount(static_cast<int>(snapshots_.size()));
  for (int row = 0; row < table_->rowCount(); ++row) {
    const Snapshot& s = snapshots_[static_cast<std::size_t>(row)];
    table_->setItem(row, 0, new QTableWidgetItem(QLocale().toString(s.when, QLocale::ShortFormat)));
    table_->setItem(row, 1, new QTableWidgetItem(s.note));
  }
  table_->setVisible(!snapshots_.empty());
  empty_->setVisible(snapshots_.empty());
  if (!snapshots_.empty()) table_->selectRow(0);
  update_buttons();
}

const Snapshot* SnapshotsDialog::selected() const {
  const auto rows = table_->selectionModel()->selectedRows();
  if (rows.isEmpty()) return nullptr;
  const auto i = static_cast<std::size_t>(rows.first().row());
  return i < snapshots_.size() ? &snapshots_[i] : nullptr;
}

void SnapshotsDialog::update_buttons() {
  const bool any = selected() != nullptr;
  take_->setEnabled(copies_allowed_);
  restore_->setEnabled(any && copies_allowed_);
  copy_->setEnabled(any && copies_allowed_);
  delete_->setEnabled(any);
}

void SnapshotsDialog::say(const QString& text, bool error) {
  message_->setText(text);
  message_->setObjectName(error ? QStringLiteral("error") : QStringLiteral("snapshots_message"));
  message_->style()->unpolish(message_);
  message_->style()->polish(message_);
  message_->show();
}

bool SnapshotsDialog::take() {
  if (!copies_allowed_) return false;
  QString error;
  if (take_snapshot(plan_, note_->text(), &error).isEmpty()) {
    say(error, true);
    return false;
  }
  note_->clear();
  reload();
  say(tr("Snapshot taken."));
  return true;
}

bool SnapshotsDialog::restore_selected() {
  const Snapshot* s = selected();
  if (!s || !copies_allowed_) return false;
  QString error;
  const bool ok = do_restore_(s->path, &error);
  reload();
  say(ok ? tr("The plan is back to that snapshot.") : error, !ok);
  return ok;
}

bool SnapshotsDialog::copy_selected() {
  const Snapshot* s = selected();
  if (!s || !copies_allowed_) return false;
  QString error;
  if (!do_copy_(s->path, &error)) {
    say(error, true);
    return false;
  }
  accept();
  return true;
}

bool SnapshotsDialog::trash_selected() {
  const Snapshot* s = selected();
  if (!s) return false;
  QFile file(s->path);
  if (!file.moveToTrash()) {
    say(tr("The snapshot could not be moved to the trash, so it was left where it is. %1").arg(file.errorString()), true);
    return false;
  }
  reload();
  say(tr("Moved the snapshot to the trash."));
  return true;
}

}  // namespace retiretier::app
