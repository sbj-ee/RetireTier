#include "edit_plan_dialog.hpp"

#include <QDialogButtonBox>
#include <QPushButton>
#include <QVBoxLayout>

#include "plan_editor.hpp"

namespace retiretier::app {

EditPlanDialog::EditPlanDialog(QWidget* parent) : QDialog(parent) {
  setObjectName(QStringLiteral("edit_plan_dialog"));
  setWindowTitle(tr("Edit Plan"));
  setModal(true);
  setWindowModality(Qt::WindowModal);
  setSizeGripEnabled(true);
  setMinimumSize(780, 560);
  resize(900, 700);

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(12, 12, 12, 12);
  layout->setSpacing(10);

  editor_ = new PlanEditor(this);
  layout->addWidget(editor_, 1);

  buttons_ = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Apply | QDialogButtonBox::Cancel, this);
  buttons_->setObjectName(QStringLiteral("edit_plan_buttons"));
  ok_button_ = buttons_->button(QDialogButtonBox::Ok);
  apply_button_ = buttons_->button(QDialogButtonBox::Apply);
  cancel_button_ = buttons_->button(QDialogButtonBox::Cancel);

  if (ok_button_) {
    ok_button_->setObjectName(QStringLiteral("edit_plan_ok"));
    ok_button_->setToolTip(tr("Save all edits to the plan file, rerun the projection, and close this dialog."));
  }
  if (apply_button_) {
    apply_button_->setObjectName(QStringLiteral("edit_plan_apply"));
    apply_button_->setToolTip(
        tr("Save all edits to the plan file and update Summary, Years, Charts, and Compare while keeping this dialog open."));
  }
  if (cancel_button_) {
    cancel_button_->setObjectName(QStringLiteral("edit_plan_cancel"));
    cancel_button_->setToolTip(
        tr("Discard any unapplied edits since opening this dialog (or since the last Apply) and close."));
  }

  connect(buttons_, &QDialogButtonBox::accepted, this, &EditPlanDialog::accept);
  connect(buttons_, &QDialogButtonBox::rejected, this, &EditPlanDialog::reject);
  if (apply_button_) {
    connect(apply_button_, &QPushButton::clicked, this, [this] { apply_changes(); });
  }

  layout->addWidget(buttons_);
}

void EditPlanDialog::open_for_editing(const QString& plan_display_name) {
  if (plan_display_name.isEmpty()) {
    setWindowTitle(tr("Edit Plan"));
  } else {
    setWindowTitle(tr("Edit Plan — %1").arg(plan_display_name));
  }
  if (!editor_->is_staged_session()) {
    editor_->begin_staged_session();
  }
  open();
  raise();
  activateWindow();
}

bool EditPlanDialog::apply_changes() {
  return editor_->apply_staged();
}

void EditPlanDialog::accept() {
  if (!editor_->apply_staged()) {
    return;  // Keep dialog open so the user can fix the validation error.
  }
  editor_->end_staged_session();
  QDialog::accept();
}

void EditPlanDialog::reject() {
  editor_->discard_staged();
  QDialog::reject();
}

}  // namespace retiretier::app
