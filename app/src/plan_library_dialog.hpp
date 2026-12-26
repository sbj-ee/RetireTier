#pragma once

#include <QDialog>
#include <vector>

#include "plan_library.hpp"

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace retiretier::app {

// My Plans: every plan in the library, with search, and what can be done
// with the one selected. Done by accept() when a plan is to be opened.
class PlanLibraryDialog : public QDialog {
  Q_OBJECT

 public:
  // current: the plan open in the window, which can't be archived or deleted,
  // nor renamed when current_fixed (it is locked or has unsaved edits). plain_copies: whether unencrypted plans may
  // be duplicated.
  PlanLibraryDialog(PlanLibrary& library, const QString& current, bool current_fixed, bool plain_copies,
                    QWidget* parent = nullptr);

  const QString& chosen() const { return chosen_; }  // the plan to open
  bool wants_new() const { return wants_new_; }
  bool wants_browse() const { return wants_browse_; }
  const QString& wants_compare() const { return wants_compare_; }  // the plan to compare with others

  // Also for tests: what the buttons do, without their questions.
  bool rename_selected(const QString& name);
  bool duplicate_selected();
  bool archive_selected();  // or restore, while the archive is shown
  bool trash_selected();
  void toggle_favorite();
  bool select(const QString& path);
  QString selected() const;
  QTableWidget* table() const { return table_; }
  QLineEdit* search() const { return search_; }
  QCheckBox* show_archived() const { return archived_; }
  QLabel* message() const { return message_; }

 signals:
  void moved(const QString& from, const QString& to);

 private:
  void reload(const QString& keep = {});
  void filter();
  void update_buttons();
  void open_selected();
  void say(const QString& text, bool error = false);
  const PlanEntry* entry() const;

  PlanLibrary& library_;
  QString current_;
  bool current_fixed_, plain_copies_;
  QString chosen_;
  bool wants_new_ = false, wants_browse_ = false;
  QString wants_compare_;
  std::vector<PlanEntry> entries_;
  QLineEdit* search_ = nullptr;
  QCheckBox* archived_ = nullptr;
  QTableWidget* table_ = nullptr;
  QLabel *folder_ = nullptr, *empty_ = nullptr, *message_ = nullptr;
  QPushButton *open_ = nullptr, *rename_ = nullptr, *duplicate_ = nullptr, *favorite_ = nullptr, *archive_ = nullptr,
              *delete_ = nullptr, *compare_ = nullptr;
};

}  // namespace retiretier::app
