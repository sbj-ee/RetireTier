#pragma once

#include <QDialog>

class QDialogButtonBox;
class QPushButton;

namespace retiretier::app {

class PlanEditor;

// Modal dialog hosting PlanEditor with Apply, OK, and Cancel semantics.
// Edits are staged in memory until Apply or OK is clicked; Cancel discards
// unapplied changes without mutating the active plan or file on disk.
class EditPlanDialog : public QDialog {
  Q_OBJECT

 public:
  explicit EditPlanDialog(QWidget* parent = nullptr);
  ~EditPlanDialog() override = default;

  PlanEditor* editor() const { return editor_; }
  QDialogButtonBox* button_box() const { return buttons_; }
  QPushButton* ok_button() const { return ok_button_; }
  QPushButton* apply_button() const { return apply_button_; }
  QPushButton* cancel_button() const { return cancel_button_; }

  // Begins a staged editing session and opens the dialog as window-modal.
  void open_for_editing(const QString& plan_display_name = {});

  // Applies staged changes to disk without closing the dialog.
  bool apply_changes();

 public slots:
  void accept() override;
  void reject() override;

 private:
  PlanEditor* editor_ = nullptr;
  QDialogButtonBox* buttons_ = nullptr;
  QPushButton* ok_button_ = nullptr;
  QPushButton* apply_button_ = nullptr;
  QPushButton* cancel_button_ = nullptr;
};

}  // namespace retiretier::app
