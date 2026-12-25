#include "new_plan_dialog.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QVBoxLayout>
#include <algorithm>
#include <exception>

#include "labels.hpp"
#include "plan_checklist.hpp"
#include "plan_editor.hpp"
#include "plan_library.hpp"
#include "retiretier/plan.hpp"

namespace retiretier::app {

namespace {

// Dates as people in the US write them, or as the plan file does.
QDate typed_date(const QString& text) {
  const QString t = text.trimmed();
  for (const QString& format : {QStringLiteral("M/d/yyyy"), QStringLiteral("yyyy-M-d")}) {
    const QDate d = QDate::fromString(t, format);
    if (d.isValid()) return d;
  }
  return {};
}

std::optional<int> typed_whole(const QString& text) {
  bool ok = false;
  const int n = text.trimmed().toInt(&ok);
  return ok ? std::optional<int>(n) : std::nullopt;
}

}  // namespace

std::optional<QString> typed_dollars(const QString& text) {
  static const QRegularExpression amount(
      QStringLiteral("^\\$?\\s*(\\d{1,12}|\\d{1,3}(?:,\\d{3}){1,3})(\\.\\d{1,2})?$"));
  const auto m = amount.match(text.trimmed());
  if (!m.hasMatch()) return std::nullopt;
  return m.captured(1).remove(QLatin1Char(',')) + m.captured(2);
}

NewPlanDialog::NewPlanDialog(const QDate& today, bool must_encrypt, QWidget* parent) : QDialog(parent) {
  setObjectName(QStringLiteral("new_plan_dialog"));
  setWindowTitle(tr("New Plan"));
  setModal(true);
  resize(620, 720);

  auto* outer = new QVBoxLayout(this);
  auto* intro = new QLabel(tr("Start with the basics; estimates are fine. You can change anything later, and add "
                              "pensions, a brokerage account, Medicare details and more, in Edit Plan."),
                           this);
  intro->setWordWrap(true);
  outer->addWidget(intro);
  auto* needed = new QPushButton(tr("What you'll need…"), this);
  needed->setObjectName(QStringLiteral("new_checklist"));
  needed->setToolTip(tr("A checklist of what to have at hand and which document shows it, to read or print."));
  needed->setAutoDefault(false);
  connect(needed, &QPushButton::clicked, this, [this] { ChecklistDialog(this).exec(); });
  outer->addWidget(needed, 0, Qt::AlignLeft);

  auto* scroll = new QScrollArea(this);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  auto* body = new QWidget(scroll);
  auto* layout = new QVBoxLayout(body);

  const auto line = [body](const QString& name, const QString& placeholder, const QString& tip) {
    auto* l = new QLineEdit(body);
    l->setObjectName(name);
    l->setPlaceholderText(placeholder);
    l->setToolTip(tip);
    return l;
  };

  auto* household = new QGroupBox(tr("Household"), body);
  auto* form = new QFormLayout(household);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  name_ = line(QStringLiteral("new_name"), {}, tr("What to call this plan. My Plans lists it by this name."));
  name_->setText(tr("My plan"));
  form->addRow(tr("Plan name"), name_);
  status_ = new QComboBox(household);
  status_->setObjectName(QStringLiteral("new_status"));
  status_->setToolTip(tr("How you file your federal tax return."));
  for (const char* code : {"mfj", "single", "hoh"}) {
    status_->addItem(choice_label(QLatin1String(code)), QLatin1String(code));
  }
  form->addRow(tr("Filing status"), status_);
  state_ = new QComboBox(household);
  state_->setObjectName(QStringLiteral("new_state"));
  state_->setToolTip(tr("The state you pay income tax to. RetireTier has rules for these states only; with another, "
                        "the plan figures federal tax."));
  state_->addItem(tr("Another state (federal tax only)"), QString());
  for (const char* code : {"us-az", "us-fl", "us-tn", "us-tx", "us-wi"}) {
    state_->addItem(choice_label(QLatin1String(code)), QLatin1String(code));
  }
  form->addRow(tr("State"), state_);
  // Balances are as of the end of the year before: late in the year, the next
  // year is the one to plan from.
  first_year_ = line(QStringLiteral("new_first_year"), {}, tr("The first calendar year of the plan."));
  first_year_->setText(QString::number(today.month() >= 7 ? today.year() + 1 : today.year()));
  form->addRow(tr("First year"), first_year_);
  last_age_ = line(QStringLiteral("new_last_age"), {},
                   tr("The plan ends in the year the younger person reaches this age."));
  last_age_->setText(QStringLiteral("95"));
  form->addRow(tr("Plan to age"), last_age_);
  layout->addWidget(household);

  balances_note_ = new QLabel(body);
  balances_note_->setWordWrap(true);
  balances_note_->setProperty("mutedNote", true);
  layout->addWidget(balances_note_);

  for (int i = 0; i < 2; ++i) {
    PersonFields& p = people_[i];
    const QString prefix = QStringLiteral("new_person%1_").arg(i + 1);
    p.box = new QGroupBox(i == 0 ? tr("You") : tr("Spouse"), body);
    auto* f = new QFormLayout(p.box);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    p.name = line(prefix + QStringLiteral("name"), i == 0 ? tr("You") : tr("Spouse"),
                  tr("A name to show in tables and charts."));
    p.birth = line(prefix + QStringLiteral("birth"), tr("MM/DD/YYYY"),
                   tr("Birth date. It sets when Medicare and required withdrawals start."));
    p.traditional = line(prefix + QStringLiteral("traditional"), tr("e.g. $500,000"),
                         tr("Traditional IRA, 401(k), 403(b) and similar pre-tax accounts, added up."));
    p.roth = line(prefix + QStringLiteral("roth"), tr("e.g. $50,000"), tr("Roth IRA and Roth 401(k), added up."));
    p.ss = line(prefix + QStringLiteral("ss"), tr("e.g. $30,000"),
                tr("Social Security a year, in today's dollars. Your statement at ssa.gov shows it by claiming age."));
    p.ss_from = line(prefix + QStringLiteral("ss_from"), tr("e.g. 2028"),
                     tr("The first calendar year of Social Security, or the year it started."));
    f->addRow(tr("Name"), p.name);
    f->addRow(tr("Birth date"), p.birth);
    f->addRow(tr("Traditional IRA / 401(k)"), p.traditional);
    f->addRow(tr("Roth"), p.roth);
    f->addRow(tr("Social Security a year"), p.ss);
    f->addRow(tr("Social Security from year"), p.ss_from);
    layout->addWidget(p.box);
  }

  auto* money = new QGroupBox(tr("Spending and assumptions"), body);
  auto* mf = new QFormLayout(money);
  mf->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  spending_ = line(QStringLiteral("new_spending"), tr("e.g. $80,000"),
                   tr("What you spend a year, not counting income tax. It grows with inflation."));
  cash_ = line(QStringLiteral("new_cash"), tr("e.g. $40,000"), tr("Bank savings that can pay for spending."));
  return_ = line(QStringLiteral("new_return"), {}, tr("What the retirement accounts earn a year. An assumption."));
  return_->setText(QStringLiteral("5"));
  inflation_ = line(QStringLiteral("new_inflation"), {},
                    tr("Grows spending, Social Security and the tax brackets each year. An assumption."));
  inflation_->setText(QStringLiteral("2.5"));
  mf->addRow(tr("Spending a year"), spending_);
  mf->addRow(tr("Cash savings"), cash_);
  mf->addRow(tr("Investment return %"), return_);
  mf->addRow(tr("Inflation %"), inflation_);
  layout->addWidget(money);

  encrypt_ = new QCheckBox(tr("Protect the file with a passphrase"), body);
  encrypt_->setObjectName(QStringLiteral("new_encrypt"));
  encrypt_->setToolTip(must_encrypt ? tr("Your privacy preferences allow only encrypted plan files.")
                                    : tr("Encrypts the plan file. The plan can't be recovered if you forget it."));
  encrypt_->setChecked(must_encrypt);
  encrypt_->setEnabled(!must_encrypt);
  layout->addWidget(encrypt_);
  layout->addStretch(1);
  scroll->setWidget(body);
  outer->addWidget(scroll, 1);

  error_ = new QLabel(this);
  error_->setObjectName(QStringLiteral("error"));
  error_->setWordWrap(true);
  error_->hide();
  outer->addWidget(error_);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  buttons->button(QDialogButtonBox::Ok)->setText(tr("Create plan"));
  buttons->button(QDialogButtonBox::Ok)->setMinimumWidth(130);  // its bold text is wider than the hint
  buttons->button(QDialogButtonBox::Ok)->setToolTip(tr("Save the plan in your plans folder and see its results."));
  connect(buttons, &QDialogButtonBox::accepted, this, &NewPlanDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &NewPlanDialog::reject);
  outer->addWidget(buttons);

  connect(status_, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { update_controls(); });
  connect(first_year_, &QLineEdit::textChanged, this, [this] { update_controls(); });
  update_controls();
}

bool NewPlanDialog::joint() const { return status_->currentData().toString() == QLatin1String("mfj"); }

QString NewPlanDialog::plan_name() const { return name_->text().trimmed(); }

void NewPlanDialog::set_error(const QString& message) {
  error_->setText(message);
  error_->show();
}

bool NewPlanDialog::encrypt() const { return encrypt_->isChecked(); }

void NewPlanDialog::update_controls() {
  people_[1].box->setVisible(joint());
  const auto year = typed_whole(first_year_->text());
  balances_note_->setText(year ? tr("Enter balances as of December 31, %1, or your best guess.").arg(*year - 1)
                               : tr("Enter balances as of the end of the year before the first year."));
}

std::optional<nlohmann::json> NewPlanDialog::plan(QString* error) const {
  const auto fail = [error](const QString& message) {
    if (error) *error = message;
    return std::nullopt;
  };
  if (const QString problem = PlanLibrary::name_problem(name_->text()); !problem.isEmpty()) return fail(problem);
  const auto first = typed_whole(first_year_->text());
  if (!first || *first < 2025 || *first > 2100) return fail(tr("First year: a year like 2027."));
  const auto age = typed_whole(last_age_->text());
  if (!age || *age < 50 || *age > 120) return fail(tr("Plan to age: an age from 50 to 120."));

  nlohmann::json doc;
  doc["name"] = plan_name().toStdString();
  doc["start_year"] = *first;
  doc["filing_status"] = status_->currentData().toString().toStdString();
  if (!state_->currentData().toString().isEmpty()) doc["state"] = state_->currentData().toString().toStdString();

  int last_birth_year = 0;
  QString first_name;
  doc["people"] = nlohmann::json::array();
  for (int i = 0; i < (joint() ? 2 : 1); ++i) {
    const PersonFields& p = people_[i];
    const QString name = p.name->text().trimmed().isEmpty() ? p.name->placeholderText() : p.name->text().trimmed();
    if (i == 0) {
      first_name = name;
    } else if (name == first_name) {
      return fail(tr("Give each person a different name."));
    }
    const QDate birth = typed_date(p.birth->text());
    if (!birth.isValid()) return fail(tr("%1: enter the birth date as MM/DD/YYYY.").arg(name));
    if (birth.year() < 1900 || birth.year() >= *first) return fail(tr("%1: check the birth date's year.").arg(name));
    last_birth_year = std::max(last_birth_year, birth.year());
    nlohmann::json person{{"name", name.toStdString()},
                          {"birth_date", birth.toString(Qt::ISODate).toStdString()}};
    const auto amount = [&](const QLineEdit* field, const char* key, const QString& label) {
      if (field->text().trimmed().isEmpty()) return QString();
      const auto dollars = typed_dollars(field->text());
      if (!dollars) return tr("%1, %2: an amount like $500,000.").arg(name, label);
      person[key] = dollars->toStdString();
      return QString();
    };
    for (const QString& problem : {amount(p.traditional, "traditional_balance", tr("Traditional IRA / 401(k)")),
                                   amount(p.roth, "roth_balance", tr("Roth")),
                                   amount(p.ss, "social_security_annual", tr("Social Security a year"))}) {
      if (!problem.isEmpty()) return fail(problem);
    }
    if (person.contains("social_security_annual")) {
      const auto from = typed_whole(p.ss_from->text());
      if (!from || *from < 1950 || *from > 2150) {
        return fail(tr("%1: enter the year Social Security starts, like 2028.").arg(name));
      }
      person["social_security_start_year"] = *from;
    } else if (!p.ss_from->text().trimmed().isEmpty()) {
      return fail(tr("%1: enter Social Security a year, or clear the year it starts.").arg(name));
    }
    doc["people"].push_back(std::move(person));
  }
  const int last = last_birth_year + *age;
  if (last < *first) return fail(tr("Plan to age: the plan would end before its first year."));
  doc["end_year"] = last;

  const auto spending = typed_dollars(spending_->text());
  if (!spending) return fail(tr("Spending a year: an amount like $80,000."));
  doc["spending"] = spending->toStdString();
  if (!cash_->text().trimmed().isEmpty()) {
    const auto cash = typed_dollars(cash_->text());
    if (!cash) return fail(tr("Cash savings: an amount like $40,000."));
    doc["cash_balance"] = cash->toStdString();
  }

  const auto growth = percent_to_rate(return_->text());
  if (!growth) return fail(tr("Investment return: a percentage like 5."));
  const auto inflation = percent_to_rate(inflation_->text());
  if (!inflation) return fail(tr("Inflation: a percentage like 2.5."));
  doc["investment_return"] = growth->toStdString();
  // One assumption for all that follows prices; Edit Plan has each by itself.
  const std::string prices = inflation->toStdString();
  for (const char* key : {"inflation", "spending_growth", "ss_cola"}) doc[key] = prices;
  for (const char* key : {"cpi_u", "chained_cpi_u", "part_b_premium", "awi", "part_d_premium"}) {
    doc["rules_growth"][key] = prices;
  }
  try {
    (void)plans_from_json(doc);
  } catch (const std::exception& e) {
    return fail(QString::fromUtf8(e.what()));
  }
  return doc;
}

void NewPlanDialog::accept() {
  QString error;
  if (!plan(&error)) {
    set_error(error);
    return;
  }
  QDialog::accept();
}

}  // namespace retiretier::app
