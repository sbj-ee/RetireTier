#include "help_dialog.hpp"

#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextCursor>
#include <QUrl>
#include <QVBoxLayout>

namespace retiretier::app {

HelpDialog::HelpDialog(QWidget* parent) : QDialog(parent) {
  setObjectName(QStringLiteral("help_dialog"));
  setWindowTitle(tr("RetireTier Help"));
  resize(760, 680);
  auto* layout = new QVBoxLayout(this);
  auto* top = new QHBoxLayout();
  const auto button = [this, top](const QString& text, const QString& tip) {
    auto* b = new QPushButton(text, this);
    b->setToolTip(tip);
    b->setAutoDefault(false);
    top->addWidget(b);
    return b;
  };
  auto* back = button(tr("Back"), tr("Go back to the last page."));
  back->setEnabled(false);
  auto* guide = button(tr("Guide"), tr("How to use RetireTier, step by step."));
  auto* glossary = button(tr("Glossary"), tr("What the words mean."));
  find_ = new QLineEdit(this);
  find_->setPlaceholderText(tr("Find on this page"));
  find_->setClearButtonEnabled(true);
  find_->setToolTip(tr("Type a word and press Enter; Enter again finds the next one."));
  top->addWidget(find_, 1);
  layout->addLayout(top);
  text_ = new QTextBrowser(this);
  text_->setOpenLinks(false);  // follow() decides
  layout->addWidget(text_, 1);
  message_ = new QLabel(this);
  message_->setWordWrap(true);
  message_->hide();
  layout->addWidget(message_);

  connect(back, &QPushButton::clicked, text_, &QTextBrowser::backward);
  connect(text_, &QTextBrowser::backwardAvailable, back, &QPushButton::setEnabled);
  connect(guide, &QPushButton::clicked, this, [this] { show_page(QStringLiteral("guide.md")); });
  connect(glossary, &QPushButton::clicked, this, [this] { show_page(QStringLiteral("glossary.md")); });
  connect(text_, &QTextBrowser::anchorClicked, this, &HelpDialog::follow);
  connect(find_, &QLineEdit::returnPressed, this, [this] { find(find_->text()); });
}

bool HelpDialog::show_page(const QString& name) {
  if (name.contains(QLatin1Char('/')) || !QFile::exists(QStringLiteral(":/docs/") + name)) return false;
  message_->hide();
  text_->setSource(QUrl(QStringLiteral("qrc:/docs/") + name));
  return true;
}

void HelpDialog::follow(const QUrl& link) {
  if (link.scheme() == QLatin1String("https") || link.scheme() == QLatin1String("http")) {
    QDesktopServices::openUrl(link);
    return;
  }
  if (show_page(link.fileName())) return;
  message_->setText(tr("%1 isn't part of the app's help. It is in RetireTier's source code.").arg(link.fileName()));
  message_->show();
}

bool HelpDialog::find(const QString& words) {
  message_->hide();
  if (words.trimmed().isEmpty() || text_->find(words)) return true;
  const QTextCursor here = text_->textCursor();
  text_->moveCursor(QTextCursor::Start);
  if (text_->find(words)) return true;
  text_->setTextCursor(here);
  message_->setText(tr("\"%1\" isn't on this page.").arg(words));
  message_->show();
  return false;
}

}  // namespace retiretier::app
