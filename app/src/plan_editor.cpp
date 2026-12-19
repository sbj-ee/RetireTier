#include "plan_editor.hpp"

#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QVBoxLayout>
#include <exception>

#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"
#include "retiretier/plan.hpp"

namespace retiretier::app {

using nlohmann::json;

QString rate_to_percent(const QString& rate) {
  try {
    const Decimal d = Decimal::parse(rate.trimmed().toStdString());
    const Decimal p = d.scale() >= 2 ? Decimal::from_units(d.units(), d.scale() - 2)
                                     : Decimal::from_units(d.units() * (d.scale() == 1 ? 10 : 100), 0);
    return QString::fromStdString(p.to_string());
  } catch (const std::exception&) {
    return {};
  }
}

std::optional<QString> percent_to_rate(QString percent) {
  percent = percent.trimmed();
  if (percent.endsWith(QLatin1Char('%'))) percent.chop(1);
  try {
    const Decimal d = Decimal::parse(percent.trimmed().toStdString());
    return QString::fromStdString(Decimal::from_units(d.units(), d.scale() + 2).to_string());
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

namespace {

JsonPath parse_key(const QString& key) {
  JsonPath p;
  for (const QString& part : key.split(QLatin1Char('/'))) {
    bool number = false;
    const uint i = part.toUInt(&number);
    if (number) {
      p.emplace_back(std::size_t{i});
    } else {
      p.emplace_back(part.toStdString());
    }
  }
  return p;
}

QString read_file(const QString& path, bool* ok) {
  QFile f(path);
  *ok = f.open(QIODevice::ReadOnly);
  return *ok ? QString::fromUtf8(f.readAll()) : QString();
}

}  // namespace

PlanEditor::PlanEditor(QWidget* parent) : QWidget(parent) {
  auto* outer = new QVBoxLayout(this);
  message_ = new QLabel(this);
  message_->setWordWrap(true);
  message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  message_->setObjectName(QStringLiteral("editor_message"));
  outer->addWidget(message_);
  auto* scroll = new QScrollArea(this);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  body_ = new QWidget(scroll);
  body_layout_ = new QVBoxLayout(body_);
  scroll->setWidget(body_);
  outer->addWidget(scroll, 1);
  setMinimumWidth(340);
  note_ = new QLabel(tr("Changes are saved to the plan file when you leave a field or press Enter, after the whole "
                        "plan checks out; only that value changes in the file. Leave an optional field empty to "
                        "remove it. Rates are percentages. Variants patch the base plan, so a change here reaches "
                        "them too unless they set the field themselves. Everything else in the file (variants, "
                        "MAGI history, the brokerage account, income...) stays as it is: edit it in a text editor "
                        "and save, and the app picks it up."),
                     body_);
  note_->setWordWrap(true);
  note_->setEnabled(false);  // secondary text
  show_message(tr("Open a plan file to edit it."), false);
}

void PlanEditor::show_message(const QString& text, bool error) {
  message_->setText(text);
  message_->setProperty("error", error);
  message_->setStyleSheet(error ? QStringLiteral("QLabel { color: #dc3c3d; font-weight: bold; }") : QString());
}

void PlanEditor::load(const QString& path) {
  bool ok = false;
  const QString content = read_file(path, &ok);
  if (path == path_ && text_ && ok && content.toStdString() == text_->text()) return;  // ours, or unchanged
  path_ = path;
  if (!ok) {
    text_.reset();
    body_->setEnabled(false);
    show_message(tr("Cannot read %1.").arg(path), true);
    return;
  }
  try {
    auto next = std::make_unique<JsonText>(content.toStdString());
    if (!next->value().is_object()) throw JsonTextError("the plan file is not a JSON object");
    const int people = next->value().contains("people") && next->value()["people"].is_array()
                           ? static_cast<int>(next->value()["people"].size())
                           : 0;
    const nlohmann::json& doc = next->value();
    const auto nonempty = [&](const char* key) {
      return doc.contains(key) && doc[key].is_object() && !doc[key].empty();
    };
    bool legacy = false;
    if (nonempty("wisconsin_credits") && !nonempty("deductions")) {
      for (const char* key : {"medical_expenses", "property_tax", "mortgage_interest", "charitable_gifts"}) {
        legacy = legacy || doc["wisconsin_credits"].contains(key);
      }
    }
    text_ = std::move(next);
    if (people != people_ || legacy != legacy_deductions_ || fields_.empty()) {
      people_ = people;
      legacy_deductions_ = legacy;
      build();
    }
    body_->setEnabled(true);
    fill();
    show_message(tr("Editing %1.").arg(QFileInfo(path).fileName()), false);
  } catch (const std::exception& e) {
    text_.reset();
    body_->setEnabled(false);
    show_message(tr("The file is not valid JSON, so the form is off until it is: %1").arg(QString::fromUtf8(e.what())),
                 true);
  }
}

void PlanEditor::build() {
  // Clear what was there (the note stays).
  while (QLayoutItem* item = body_layout_->takeAt(0)) {
    if (item->widget() != note_) delete item->widget();
    delete item;
  }
  fields_.clear();

  const auto section = [this](const QString& title) {
    auto* box = new QGroupBox(title, body_);
    auto* form = new QFormLayout(box);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    body_layout_->addWidget(box);
    return form;
  };

  QFormLayout* plan = section(tr("Plan"));
  add(plan, tr("Name"), QStringLiteral("name"), Kind::Text, true, tr("Shown when comparing with the variants"));
  add(plan, tr("First year"), QStringLiteral("start_year"), Kind::Year, false);
  add(plan, tr("Last year"), QStringLiteral("end_year"), Kind::Year, false);
  add(plan, tr("Filing status"), QStringLiteral("filing_status"), Kind::Choice, false, {},
      {QStringLiteral("single"), QStringLiteral("mfj"), QStringLiteral("mfs"), QStringLiteral("hoh"),
       QStringLiteral("qss")});
  add(plan, tr("State"), QStringLiteral("state"), Kind::Choice, true, tr("Empty: federal only"),
      {QString(), QStringLiteral("us-wi")});
  add(plan, tr("Investment return %"), QStringLiteral("investment_return"), Kind::Rate, true,
      tr("Annual return on the retirement accounts"));
  add(plan, tr("Inflation %"), QStringLiteral("inflation"), Kind::Rate, true,
      tr("Taken out for start-year dollars; changes nothing else"));

  QFormLayout* money = section(tr("Spending and cash"));
  add(money, tr("Spending"), QStringLiteral("spending"), Kind::Money, true,
      tr("After-tax spending in first-year dollars. Empty: taxes are only reported"));
  add(money, tr("Spending growth %"), QStringLiteral("spending_growth"), Kind::Rate, true);
  add(money, tr("Cash balance"), QStringLiteral("cash_balance"), Kind::Money, true);
  add(money, tr("Cash return %"), QStringLiteral("cash_return"), Kind::Rate, true);
  add(money, tr("Withdrawal order"), QStringLiteral("withdrawal_order"), Kind::Choice, true,
      tr("What pays spending first after income and cash. Empty: brokerage first"),
      {QString(), QStringLiteral("brokerage_first"), QStringLiteral("traditional_first")});
  add(money, tr("Tax rate on traditional money left %"), QStringLiteral("ending_traditional_tax_rate"), Kind::Rate,
      true, tr("For the after-tax ending value"));

  QFormLayout* conv = section(tr("Roth conversions"));
  add(conv, tr("Strategy"), QStringLiteral("conversions/strategy"), Kind::Choice, true,
      tr("fill_bracket fills a tax bracket each year; fixed amounts by year are edited in the file"),
      {QString(), QStringLiteral("none"), QStringLiteral("fill_bracket"), QStringLiteral("fixed")});
  add(conv, tr("Fill up to bracket %"), QStringLiteral("conversions/fill_rate"), Kind::Rate, true);
  add(conv, tr("From year"), QStringLiteral("conversions/first_year"), Kind::Year, true);
  add(conv, tr("Through year"), QStringLiteral("conversions/last_year"), Kind::Year, true);
  add(conv, tr("Stay within IRMAA tier"), QStringLiteral("conversions/max_irmaa_tier"), Kind::Integer, true,
      tr("0 is no surcharge"));
  add(conv, tr("Keep income under % of poverty line"), QStringLiteral("conversions/max_aca_income_percent"),
      Kind::Integer, true, tr("For the premium tax credit, e.g. 400"));

  // Deductions: federal Schedule A (itemizing when it beats the standard
  // deduction) and Wisconsin's credits. A file from before `deductions`
  // keeps them in wisconsin_credits, and they are edited there.
  const QString each_year = tr("In the first year, grown each year; amounts by year are edited in the file");
  const QString ded_at = legacy_deductions_ ? QStringLiteral("wisconsin_credits/") : QStringLiteral("deductions/");
  QFormLayout* ded = section(tr("Deductions"));
  add(ded, tr("Medical expenses"), ded_at + QStringLiteral("medical_expenses"), Kind::Money, true,
      tr("Before the 7.5%-of-AGI floor: out-of-pocket costs. Medicare Part B premiums, IRMAA and Marketplace "
         "premiums are added by the plan. ") +
          each_year);
  if (!legacy_deductions_) {
    add(ded, tr("Insurance premiums"), QStringLiteral("deductions/medical_insurance_premiums"), Kind::Money, true,
        tr("Part D, Medigap, dental and vision premiums you pay (not long-term care): medical expenses "
           "federally, and Wisconsin subtracts them. ") +
            each_year);
  }
  add(ded, tr("Property tax"), ded_at + QStringLiteral("property_tax"), Kind::Money, true,
      tr("Real estate taxes, deducted with the state income tax up to the SALT limit; Wisconsin's school "
         "property tax and homestead credits count them on the home. ") +
          each_year);
  add(ded, tr("Mortgage interest"), ded_at + QStringLiteral("mortgage_interest"), Kind::Money, true, each_year);
  add(ded, tr("Gifts to charity"), ded_at + QStringLiteral("charitable_gifts"), Kind::Money, true,
      tr("Cash to public charities; not QCDs. Without itemizing, up to $1,000 ($2,000 joint) is deducted. ") +
          each_year);
  add(ded, tr("Growth %"), ded_at + QStringLiteral("growth"), Kind::Rate, true,
      legacy_deductions_ ? tr("Empty: the spending growth. Also grows rent") : tr("Empty: the spending growth"));

  QFormLayout* wi = section(tr("Wisconsin credits"));
  add(wi, tr("Rent includes heat"), QStringLiteral("wisconsin_credits/rent_includes_heat"), Kind::Flag, true,
      tr("Needed with rent: the credits count 20% of rent with heat, 25% without"),
      {QString(), QStringLiteral("true"), QStringLiteral("false")});
  add(wi, tr("Rent"), QStringLiteral("wisconsin_credits/rent"), Kind::Money, true,
      tr("For the school property tax and homestead credits. ") + each_year);
  if (!legacy_deductions_) {
    add(wi, tr("Growth %"), QStringLiteral("wisconsin_credits/growth"), Kind::Rate, true,
        tr("Of rent. Empty: the spending growth"));
  }

  for (int i = 0; i < people_; ++i) {
    const QString name = QString::fromStdString(
        text_->value()["people"][static_cast<std::size_t>(i)].value("name", std::string()));
    QFormLayout* p = section(name.isEmpty() ? tr("Person %1").arg(i + 1) : name);
    const QString at = QStringLiteral("people/%1/").arg(i);
    add(p, tr("Name"), at + QStringLiteral("name"), Kind::Text, false);
    add(p, tr("Birth date"), at + QStringLiteral("birth_date"), Kind::Date, false, tr("YYYY-MM-DD"));
    add(p, tr("Traditional balance"), at + QStringLiteral("traditional_balance"), Kind::Money, true,
        tr("On December 31 before the first year"));
    add(p, tr("Roth balance"), at + QStringLiteral("roth_balance"), Kind::Money, true);
    add(p, tr("Social Security PIA (monthly)"), at + QStringLiteral("social_security_pia"), Kind::Money, true,
        tr("With a claiming age; or use the annual benefit and start year instead"));
    add(p, tr("Claiming age"), at + QStringLiteral("social_security_claim_age"), Kind::Text, true,
        tr("62 to 70, or e.g. 66y6m"));
    add(p, tr("Social Security a year"), at + QStringLiteral("social_security_annual"), Kind::Money, true,
        tr("In first-year dollars, instead of a PIA"));
    add(p, tr("Social Security from year"), at + QStringLiteral("social_security_start_year"), Kind::Year, true);
    add(p, tr("Part D drug coverage"), at + QStringLiteral("medicare_part_d"), Kind::Flag, true,
        tr("Empty: yes"), {QString(), QStringLiteral("true"), QStringLiteral("false")});
    add(p, tr("Death date"), at + QStringLiteral("death_date"), Kind::Date, true,
        tr("Joint plans, one person at most"));
  }
  body_layout_->addWidget(note_);
  body_layout_->addStretch(1);
}

void PlanEditor::add(QFormLayout* form, const QString& label, const QString& key, Kind kind, bool optional,
                     const QString& tip, QStringList choices) {
  Field f;
  f.key = key;
  f.path = parse_key(key);
  f.kind = kind;
  f.optional = optional;
  f.choices = std::move(choices);
  if (kind == Kind::Choice || kind == Kind::Flag) {
    auto* combo = new QComboBox(body_);
    for (const QString& c : f.choices) combo->addItem(c.isEmpty() ? tr("(not set)") : c);
    f.widget = combo;
    connect(combo, qOverload<int>(&QComboBox::activated), this, [this, key] {
      if (Field* x = field(key)) commit(*x);
    });
  } else {
    auto* line = new QLineEdit(body_);
    if (optional) line->setPlaceholderText(tr("not set"));
    f.widget = line;
    connect(line, &QLineEdit::editingFinished, this, [this, key] {
      if (Field* x = field(key)) commit(*x);
    });
  }
  f.widget->setObjectName(key);
  if (!tip.isEmpty()) f.widget->setToolTip(tip);
  form->addRow(label, f.widget);
  fields_.push_back(std::move(f));
}

QString PlanEditor::shown(const Field& f) const {
  const json* v = text_ ? text_->find(f.path) : nullptr;
  if (!v || v->is_null()) return {};
  const QString raw = v->is_string() ? QString::fromStdString(v->get<std::string>()) : QString::fromStdString(v->dump());
  return f.kind == Kind::Rate ? rate_to_percent(raw) : raw;
}

void PlanEditor::fill() {
  filling_ = true;
  for (auto& f : fields_) {
    const QString t = shown(f);
    if (auto* combo = qobject_cast<QComboBox*>(f.widget)) {
      int i = static_cast<int>(f.choices.indexOf(t));
      if (i < 0) {  // a value the form doesn't list: show it as it is
        f.choices << t;
        combo->addItem(t);
        i = static_cast<int>(f.choices.size()) - 1;
      }
      combo->setCurrentIndex(i);
    } else if (auto* line = qobject_cast<QLineEdit*>(f.widget)) {
      // Amounts by year are an object: shown, not edited here.
      const json* v = text_ ? text_->find(f.path) : nullptr;
      const bool by_year = v && v->is_object();
      const QString shown_text = by_year ? tr("by year (in the file)") : t;
      line->setReadOnly(by_year);
      if (line->text() != shown_text) line->setText(shown_text);
      line->setStyleSheet({});
    }
  }
  filling_ = false;
}

PlanEditor::Field* PlanEditor::field(const QString& key) {
  for (auto& f : fields_) {
    if (f.key == key) return &f;
  }
  return nullptr;
}

const PlanEditor::Field* PlanEditor::field(const QString& key) const {
  for (const auto& f : fields_) {
    if (f.key == key) return &f;
  }
  return nullptr;
}

bool PlanEditor::has_field(const QString& key) const { return field(key) != nullptr; }

QString PlanEditor::field_text(const QString& key) const {
  const Field* f = field(key);
  if (!f) return {};
  if (auto* combo = qobject_cast<QComboBox*>(f->widget)) return f->choices.value(combo->currentIndex());
  return qobject_cast<QLineEdit*>(f->widget)->text();
}

bool PlanEditor::edit(const QString& key, const QString& text) {
  Field* f = field(key);
  if (!f) return false;
  if (auto* combo = qobject_cast<QComboBox*>(f->widget)) {
    const int i = static_cast<int>(f->choices.indexOf(text));
    if (i < 0) return false;
    combo->setCurrentIndex(i);
  } else {
    qobject_cast<QLineEdit*>(f->widget)->setText(text);
  }
  const std::string before = text_ ? text_->text() : std::string();
  commit(*f);
  return text_ && text_->text() != before;
}

void PlanEditor::commit(Field& f) {
  if (filling_ || !text_) return;
  if (auto* l = qobject_cast<QLineEdit*>(f.widget); l && l->isReadOnly()) return;
  const QString typed = field_text(f.key).trimmed();
  if (typed == shown(f)) return;  // nothing changed
  auto* line = qobject_cast<QLineEdit*>(f.widget);
  const auto refuse = [&](const QString& why) {
    if (line) line->setStyleSheet(QStringLiteral("QLineEdit { border: 2px solid #dc3c3d; }"));
    show_message(why, true);
  };

  std::optional<json> value;  // unset: remove
  if (!typed.isEmpty()) {
    const std::string s = typed.toStdString();
    try {
      switch (f.kind) {
        case Kind::Text:
          value = s;
          break;
        case Kind::Year:
        case Kind::Integer: {
          bool ok = false;
          const int n = typed.toInt(&ok);
          if (!ok || n < 0) return refuse(tr("%1: a whole number, please.").arg(f.key));
          value = n;
          break;
        }
        case Kind::Money: {
          QString m = typed;
          m.remove(QLatin1Char(',')).remove(QLatin1Char('$'));
          (void)Money::parse(m.toStdString());  // throws if not an amount
          value = m.toStdString();
          break;
        }
        case Kind::Rate: {
          const auto r = percent_to_rate(typed);
          if (!r) return refuse(tr("%1: a percentage, like 5 or 2.5.").arg(f.key));
          value = r->toStdString();
          break;
        }
        case Kind::Date:
          if (!QRegularExpression(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}$")).match(typed).hasMatch()) {
            return refuse(tr("%1: a date as YYYY-MM-DD.").arg(f.key));
          }
          value = s;
          break;
        case Kind::Choice:
          value = s;
          break;
        case Kind::Flag:
          value = typed == QLatin1String("true");
          break;
      }
    } catch (const std::exception&) {
      return refuse(tr("%1: an amount in dollars, like 70000 or 70000.50.").arg(f.key));
    }
  } else if (!f.optional) {
    return refuse(tr("%1 is required.").arg(f.key));
  }

  JsonText next = *text_;
  try {
    if (value) {
      next.set(f.path, *value);
    } else {
      next.remove(f.path);
    }
    (void)plans_from_json(next.value());  // the whole plan, variants included, must still read
  } catch (const std::exception& e) {
    return refuse(tr("Not saved: %1").arg(QString::fromUtf8(e.what())));
  }
  const std::string before = text_->text();
  if (!write(next.text())) return;
  undo_.push_back(before);
  redo_.clear();
  *text_ = std::move(next);
  if (line) line->setStyleSheet({});
  fill();  // shows the value as stored (e.g. 2.50 -> 2.5)
  show_message(tr("Saved %1.").arg(f.key), false);
  emit undo_changed();
}

bool PlanEditor::write(const std::string& text) {
  QSaveFile out(path_);
  if (!out.open(QIODevice::WriteOnly) || out.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size()) ||
      !out.commit()) {
    show_message(tr("Could not save %1: %2").arg(path_, out.errorString()), true);
    return false;
  }
  emit saved();
  return true;
}

void PlanEditor::undo() {
  if (undo_.empty() || !text_) return;
  const std::string target = undo_.back();
  if (!write(target)) return;
  redo_.push_back(text_->text());
  undo_.pop_back();
  *text_ = JsonText(target);
  fill();
  show_message(tr("Undone."), false);
  emit undo_changed();
}

void PlanEditor::redo() {
  if (redo_.empty() || !text_) return;
  const std::string target = redo_.back();
  if (!write(target)) return;
  undo_.push_back(text_->text());
  redo_.pop_back();
  *text_ = JsonText(target);
  fill();
  show_message(tr("Redone."), false);
  emit undo_changed();
}

}  // namespace retiretier::app
