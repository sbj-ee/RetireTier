#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QTextBrowser;
class QUrl;

namespace retiretier::app {

// The user guide, the glossary and the pages they link to, from the docs
// built into the app: nothing is fetched. Web links open in the browser.
class HelpDialog : public QDialog {
  Q_OBJECT

 public:
  explicit HelpDialog(QWidget* parent = nullptr);

  // A page by file name, such as "guide.md". False if it isn't built in.
  bool show_page(const QString& name);
  bool find(const QString& words);  // from here on, then from the top
  QTextBrowser* text() const { return text_; }

 private:
  void follow(const QUrl& link);
  QTextBrowser* text_ = nullptr;
  QLineEdit* find_ = nullptr;
  QLabel* message_ = nullptr;
};

}  // namespace retiretier::app
