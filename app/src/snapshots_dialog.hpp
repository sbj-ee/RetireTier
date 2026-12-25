#pragma once

#include <QDialog>
#include <functional>
#include <vector>

#include "plan_snapshots.hpp"

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace retiretier::app {

// The open plan's snapshots: take one, go back to one, open one as a plan of
// its own, or delete one.
class SnapshotsDialog : public QDialog {
  Q_OBJECT

 public:
  using Action = std::function<bool(const QString& snapshot, QString* error)>;
  // restore and open_copy are the window's; with copies_allowed false (only
  // encrypted files may be written, and this plan isn't) nothing is copied.
  SnapshotsDialog(const QString& plan, bool encrypted, bool copies_allowed, Action restore, Action open_copy,
                  QWidget* parent = nullptr);

  // Also for tests: what the buttons do, without their questions.
  bool take();
  bool restore_selected();
  bool copy_selected();
  bool trash_selected();
  QLineEdit* note() const { return note_; }
  QTableWidget* table() const { return table_; }
  QLabel* message() const { return message_; }

 private:
  void reload();
  void update_buttons();
  void say(const QString& text, bool error = false);
  const Snapshot* selected() const;

  QString plan_;
  bool copies_allowed_;
  Action do_restore_, do_copy_;
  std::vector<Snapshot> snapshots_;
  QLineEdit* note_ = nullptr;
  QTableWidget* table_ = nullptr;
  QLabel *empty_ = nullptr, *message_ = nullptr;
  QPushButton *take_ = nullptr, *restore_ = nullptr, *copy_ = nullptr, *delete_ = nullptr;
};

}  // namespace retiretier::app
