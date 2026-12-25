#pragma once

#include <QDialog>
#include <QString>
#include <vector>

class QTextBrowser;

namespace retiretier::app {

// What to have at hand when making a plan, and the document that shows it.
struct ChecklistItem {
  QString what;
  QString where;
};
struct ChecklistSection {
  QString title;
  QString note;
  std::vector<ChecklistItem> items;
};
// The first section is what New plan asks for; the rest are added in Edit
// Plan, by those they apply to.
std::vector<ChecklistSection> plan_checklist();
QString plan_checklist_html();

class ChecklistDialog : public QDialog {
  Q_OBJECT

 public:
  explicit ChecklistDialog(QWidget* parent = nullptr);
  QTextBrowser* text() const { return text_; }

 private:
  void print();
  QTextBrowser* text_ = nullptr;
};

}  // namespace retiretier::app
