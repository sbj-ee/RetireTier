#include "labels.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>

namespace retiretier::app {

namespace {

QString tr(const char* text) { return QCoreApplication::translate("labels", text); }

// The likely cause, from what the JSON parser met and what it expected.
QString likely_cause(const QString& message) {
  if (message.contains(QStringLiteral("unexpected end of input"))) {
    return tr("The file ends too soon: a closing } or ] is probably missing.");
  }
  if (message.contains(QStringLiteral("missing closing quote"))) return tr("A closing quote (\") is missing.");
  if (message.contains(QStringLiteral("unexpected ','"))) return tr("There is probably an extra comma.");
  if (message.contains(QStringLiteral("unexpected '}'")) || message.contains(QStringLiteral("unexpected ']'"))) {
    return tr("There is probably an extra comma just before it, or a value is missing.");
  }
  if (message.contains(QStringLiteral("unexpected string literal"))) {
    return tr("A comma or colon is probably missing just before it.");
  }
  return tr("Look for a missing or extra comma, quote or bracket.");
}

}  // namespace

QString choice_label(const QString& code) {
  static const QHash<QString, const char*> labels{
      // Filing status.
      {QStringLiteral("single"), "Single"},
      {QStringLiteral("mfj"), "Married filing jointly"},
      {QStringLiteral("mfs"), "Married filing separately"},
      {QStringLiteral("hoh"), "Head of household"},
      {QStringLiteral("qss"), "Qualifying surviving spouse"},
      // State.
      {QStringLiteral("us-wi"), "Wisconsin"},
      {QStringLiteral("us-az"), "Arizona"},
      {QStringLiteral("us-fl"), "Florida (no state income tax)"},
      {QStringLiteral("us-tn"), "Tennessee (no state income tax)"},
      {QStringLiteral("us-tx"), "Texas (no state income tax)"},
      // Withdrawal order.
      {QStringLiteral("brokerage_first"), "Brokerage first"},
      {QStringLiteral("traditional_first"), "Traditional first"},
      // Roth conversions, 72(t) method and step-up.
      {QStringLiteral("none"), "None"},
      {QStringLiteral("fill_bracket"), "Fill a tax bracket"},
      {QStringLiteral("fixed"), "Fixed amounts"},
      {QStringLiteral("rmd"), "RMD method"},
      {QStringLiteral("fixed_amortization"), "Fixed amortization"},
      {QStringLiteral("half"), "Half"},
      {QStringLiteral("full"), "Full"},
      // Lots.
      {QStringLiteral("average"), "Average cost"},
      {QStringLiteral("fifo"), "Oldest first (FIFO)"},
      {QStringLiteral("hifo"), "Highest cost first (HIFO)"},
      // A cash bucket's interest.
      {QStringLiteral("ordinary"), "Ordinary interest"},
      {QStringLiteral("treasury"), "Treasury (no state tax)"},
      {QStringLiteral("municipal"), "Municipal (no federal tax)"},
      {QStringLiteral("i_bond"), "I bond (taxed when redeemed)"},
      {QStringLiteral("true"), "Yes"},
      {QStringLiteral("false"), "No"},
  };
  const auto it = labels.constFind(code);
  return it == labels.constEnd() ? code : tr(it.value());
}

QString friendly_error(const QString& message) {
  if (!message.contains(QStringLiteral("not valid JSON")) || !message.contains(QStringLiteral("parse error"))) {
    return message;
  }
  static const QRegularExpression place(QStringLiteral("line (\\d+), column (\\d+)"));
  const auto m = place.match(message);
  const QString cause = likely_cause(message);
  if (!m.hasMatch()) return tr("The file has a typing mistake. %1").arg(cause);
  return tr("The file has a typing mistake at line %1, column %2. %3").arg(m.captured(1), m.captured(2), cause);
}

}  // namespace retiretier::app
