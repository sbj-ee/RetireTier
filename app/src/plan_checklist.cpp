#include "plan_checklist.hpp"

#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFont>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextDocument>
#include <QVBoxLayout>

namespace retiretier::app {

namespace {
QString tr(const char* text) { return QCoreApplication::translate("PlanChecklist", text); }
}  // namespace

std::vector<ChecklistSection> plan_checklist() {
  return {
      {tr("To start a plan"),
       tr("New plan asks for these. Estimates are fine. Balances, Social Security and cash can be added later."),
       {
           {tr("Birth dates"), tr("Yours, and your spouse's if you file jointly")},
           {tr("Filing status"), tr("The top of last year's Form 1040")},
           {tr("Traditional IRA and 401(k) balances"), tr("Year-end statements, for December 31 before the plan's first year")},
           {tr("Roth IRA and Roth 401(k) balances"), tr("Year-end statements, for the same date")},
           {tr("Social Security benefit, and the year it starts"),
            tr("Your Social Security Statement, at ssa.gov/myaccount. It gives monthly amounts: multiply by 12. If you "
               "already get benefits, Form SSA-1099")},
           {tr("If you're widowed: your late spouse's birth and death dates and Social Security PIA"),
            tr("Ask Social Security for the PIA. Enter these in Edit Plan, on the People tab under More options")},
           {tr("Spending a year, not counting income tax"), tr("A year of bank and credit card statements")},
           {tr("Cash savings"), tr("Bank statements")},
       }},
      {tr("Income"),
       tr("Add what applies to you in Edit Plan, after the plan is made."),
       {
           {tr("Wages, 401(k) contributions and employer match"), tr("A recent pay stub, or Form W-2")},
           {tr("Pensions and annuities"), tr("The pension's benefit estimate, or Form 1099-R")},
           {tr("Interest"), tr("Form 1099-INT")},
           {tr("Dividends and capital gains outside the brokerage account"), tr("Forms 1099-DIV and 1099-B")},
       }},
      {tr("Brokerage account"),
       {},
       {
           {tr("Market value and cost basis"), tr("The year-end statement; the basis may be under unrealized gains")},
           {tr("Dividends, and how much of them is qualified"), tr("Form 1099-DIV, boxes 1a and 1b")},
           {tr("Capital losses carried over"), tr("Last year's Schedule D")},
       }},
      {tr("Health insurance"),
       {},
       {
           {tr("Income of the two years before the plan starts, for Medicare surcharges"),
            tr("Form 1040 of each year: adjusted gross income plus tax-exempt interest")},
           {tr("When Medicare starts, and whether you have Part D"), tr("Your Medicare card and drug plan")},
           {tr("Marketplace premium and benchmark premium, before Medicare"), tr("Form 1095-A, columns A and B")},
       }},
      {tr("Deductions"),
       tr("Only if you itemize, or might."),
       {
           {tr("Mortgage interest"), tr("Form 1098")},
           {tr("Property tax"), tr("The property tax bill")},
           {tr("Gifts to charity"), tr("Receipts, or last year's Schedule A")},
           {tr("Medical expenses and insurance premiums"), tr("Bills and receipts, or last year's Schedule A")},
       }},
  };
}

QString plan_checklist_html() {
  QString html = QStringLiteral("<h2>%1</h2><p>%2</p>")
                     .arg(tr("What you'll need for a plan"),
                          tr("You don't need Social Security numbers, account numbers, or bank or brokerage "
                             "passwords. RetireTier never asks for them."));
  for (const ChecklistSection& s : plan_checklist()) {
    html += QStringLiteral("<h3>%1</h3>").arg(s.title.toHtmlEscaped());
    if (!s.note.isEmpty()) html += QStringLiteral("<p>%1</p>").arg(s.note.toHtmlEscaped());
    html += QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"4\">");
    for (const ChecklistItem& i : s.items) {
      html += QStringLiteral("<tr><td width=\"4%\">☐</td><td width=\"42%\"><b>%1</b></td><td width=\"54%\">%2</td></tr>")
                  .arg(i.what.toHtmlEscaped(), i.where.toHtmlEscaped());
    }
    html += QStringLiteral("</table>");
  }
  return html;
}

ChecklistDialog::ChecklistDialog(QWidget* parent) : QDialog(parent) {
  setObjectName(QStringLiteral("checklist_dialog"));
  setWindowTitle(tr("What You'll Need"));
  resize(680, 620);
  auto* layout = new QVBoxLayout(this);
  text_ = new QTextBrowser(this);
  text_->setHtml(plan_checklist_html());
  layout->addWidget(text_, 1);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
  auto* print_button = buttons->addButton(tr("Print…"), QDialogButtonBox::ActionRole);
  print_button->setToolTip(tr("Print the checklist, or save it as a PDF from the print window."));
  buttons->button(QDialogButtonBox::Close)->setToolTip(tr("Go back."));
  connect(print_button, &QPushButton::clicked, this, [this] { print(); });
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget(buttons);
}

void ChecklistDialog::print() {
  QPrinter printer(QPrinter::HighResolution);
  QPrintDialog ask(&printer, this);
  if (ask.exec() != QDialog::Accepted) return;
  // A document of its own: the one on show has the theme's colors.
  QTextDocument page;
  page.setDefaultFont(QFont(font().family(), 8));  // fits one page
  page.setHtml(plan_checklist_html());
  page.print(&printer);
}

}  // namespace retiretier::app
