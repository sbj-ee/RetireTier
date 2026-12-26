#include "plan_editor.hpp"

#include <QCryptographicHash>
#include <QWidgetAction>
#include <QSet>
#include <QPixmap>
#include <QPainter>
#include <QMenu>
#include <QLocale>
#include <QIcon>
#include <QDate>
#include <QCalendarWidget>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QHeaderView>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QTableWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <cstdlib>
#include <set>
#include <utility>
#include <exception>
#include <string>

#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"
#include "labels.hpp"
#include "passphrase_dialog.hpp"
#include "retiretier/crypto.hpp"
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

JsonPath variant_patch_path(int index, const QString& patch_key) {
  JsonPath p;
  p.emplace_back(std::string("variants"));
  p.emplace_back(static_cast<std::size_t>(index));
  p.emplace_back(std::string("patch"));
  for (const QString& part : patch_key.split(QLatin1Char('/'))) {
    p.emplace_back(part.toStdString());
  }
  return p;
}

// Optional top-level objects that should be removed when their last member is cleared.
// Note: wisconsin_credits and deductions are kept if emptied (legacy/test behavior).
bool should_prune_empty_top_level(const std::string& key) {
  return key == "brokerage" || key == "recurring_income" || key == "withdrawal_limits" ||
         key == "capital_loss_carryover" || key == "rules_growth" || key == "magi_history";
}

QWidget* make_scroll_tab(QWidget* parent, QVBoxLayout** out_layout) {
  auto* scroll = new QScrollArea(parent);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* page = new QWidget(scroll);
  auto* layout = new QVBoxLayout(page);
  scroll->setWidget(page);
  *out_layout = layout;
  return scroll;
}

// A field a variant changes, as the form names it; other fields by their key
// with spaces ("spending_growth" -> "spending growth").
QString patch_key_label(const QString& key) {
  static const QHash<QString, QString> labels{
      {QStringLiteral("spending"), PlanEditor::tr("Spending")},
      {QStringLiteral("investment_return"), PlanEditor::tr("Investment return")},
      {QStringLiteral("withdrawal_order"), PlanEditor::tr("Withdrawal order")},
      {QStringLiteral("conversions/strategy"), PlanEditor::tr("Conversions")},
      {QStringLiteral("conversions/fill_rate"), PlanEditor::tr("up to bracket")},
      {QStringLiteral("conversions/max_irmaa_tier"), PlanEditor::tr("IRMAA tier at most")},
      {QStringLiteral("conversions/max_aca_income_percent"), PlanEditor::tr("% of poverty line at most")},
      {QStringLiteral("conversions/first_year"), PlanEditor::tr("conversions from")},
      {QStringLiteral("conversions/last_year"), PlanEditor::tr("conversions through")},
      {QStringLiteral("withdrawal_limits/max_bracket_rate"), PlanEditor::tr("Withdrawals: bracket at most")},
      {QStringLiteral("withdrawal_limits/max_irmaa_tier"), PlanEditor::tr("Withdrawals: IRMAA tier at most")},
  };
  const auto it = labels.constFind(key);
  if (it != labels.constEnd()) return *it;
  return key.section(QLatin1Char('/'), -1).replace(QLatin1Char('_'), QLatin1Char(' '));
}

QString patch_value_label(const QString& key, const json& v) {
  if (v.is_null()) return PlanEditor::tr("removed");
  if (v.is_array() || v.is_object()) return PlanEditor::tr("changed");
  const QString text = QString::fromStdString(v.is_string() ? v.get<std::string>() : v.dump());
  if (key == QLatin1String("investment_return") || key == QLatin1String("conversions/fill_rate") ||
      key == QLatin1String("withdrawal_limits/max_bracket_rate")) {
    const QString percent = rate_to_percent(text);
    if (!percent.isEmpty()) return percent + QLatin1Char('%');
  }
  return choice_label(text);
}

// What a variant changes, for the list. The strategy comes before its
// settings, whatever the file's order.
QString summarize_patch(const json& patch) {
  if (!patch.is_object() || patch.empty()) return PlanEditor::tr("same as base");
  QStringList parts;
  for (const auto& [k, v] : patch.items()) {
    const QString key = QString::fromStdString(k);
    if (!v.is_object()) {
      parts << PlanEditor::tr("%1: %2").arg(patch_key_label(key), patch_value_label(key, v));
      continue;
    }
    QStringList sub;
    for (const auto& [sk, sv] : v.items()) {
      const QString path = key + QLatin1Char('/') + QString::fromStdString(sk);
      const QString part = PlanEditor::tr("%1: %2").arg(patch_key_label(path), patch_value_label(path, sv));
      if (path == QLatin1String("conversions/strategy")) {
        sub.prepend(part);
      } else {
        sub << part;
      }
    }
    parts << (sub.isEmpty() ? patch_key_label(key) : sub.join(QStringLiteral(", ")));
  }
  return parts.join(QStringLiteral("; "));
}

}  // namespace

// Editor for a YearlyAmount: one constant amount, or an amount for each
// year (years not listed are 0). Opened by the "By year..." button beside
// such a field. On OK, result() is the value to write: a string, an object
// keyed by year, or null to remove the field.
class YearlyAmountDialog : public QDialog {
 public:
  YearlyAmountDialog(const QString& field_label, const json* current, QWidget* parent)
      : QDialog(parent), original_(current ? *current : json()) {
    setObjectName(QStringLiteral("yearly_amount_dialog"));
    setWindowTitle(tr("%1: amounts by year").arg(field_label));
    auto* v = new QVBoxLayout(this);
    auto* intro = new QLabel(
        tr("Use one amount for every year, or list an amount for each year. In a list, a year that is not "
           "listed is 0, and the amounts are not grown."),
        this);
    intro->setWordWrap(true);
    v->addWidget(intro);

    flat_ = new QRadioButton(tr("Same amount every year"), this);
    flat_->setObjectName(QStringLiteral("yearly_flat"));
    by_year_ = new QRadioButton(tr("Amounts by year"), this);
    by_year_->setObjectName(QStringLiteral("yearly_by_year"));
    v->addWidget(flat_);
    flat_amount_ = new QLineEdit(this);
    flat_amount_->setObjectName(QStringLiteral("yearly_flat_amount"));
    flat_amount_->setPlaceholderText(tr("not set"));
    auto* flat_row = new QHBoxLayout();
    flat_row->addSpacing(24);
    flat_row->addWidget(flat_amount_);
    v->addLayout(flat_row);
    v->addWidget(by_year_);

    table_ = new QTableWidget(0, 2, this);
    table_->setObjectName(QStringLiteral("yearly_table"));
    table_->setHorizontalHeaderLabels({tr("Year"), tr("Amount")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->verticalHeader()->setVisible(false);
    table_->setMinimumHeight(160);
    auto* table_row = new QHBoxLayout();
    table_row->addSpacing(24);
    table_row->addWidget(table_);
    v->addLayout(table_row);
    auto* row_btns = new QHBoxLayout();
    row_btns->addSpacing(24);
    add_row_ = new QPushButton(tr("Add year"), this);
    add_row_->setObjectName(QStringLiteral("yearly_add"));
    remove_row_ = new QPushButton(tr("Remove year"), this);
    remove_row_->setObjectName(QStringLiteral("yearly_remove"));
    row_btns->addWidget(add_row_);
    row_btns->addWidget(remove_row_);
    row_btns->addStretch(1);
    v->addLayout(row_btns);

    error_ = new QLabel(this);
    error_->setObjectName(QStringLiteral("yearly_error"));
    error_->setWordWrap(true);
    error_->setStyleSheet(QStringLiteral("QLabel { color: #dc3c3d; }"));
    v->addWidget(error_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->setObjectName(QStringLiteral("yearly_buttons"));
    v->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
      if (collect()) accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(add_row_, &QPushButton::clicked, this, [this] {
      by_year_->setChecked(true);
      const int row = table_->rowCount();
      table_->insertRow(row);
      table_->setItem(row, 0, new QTableWidgetItem(next_year()));
      table_->setItem(row, 1, new QTableWidgetItem(QString()));
      table_->setCurrentCell(row, 0);
      table_->editItem(table_->item(row, 0));
    });
    connect(remove_row_, &QPushButton::clicked, this, [this] {
      const int row = table_->currentRow();
      if (row >= 0) table_->removeRow(row);
    });
    connect(flat_, &QRadioButton::toggled, this, [this] { update_enabled(); });

    // Start from the value in the file.
    if (original_.is_object()) {
      by_year_->setChecked(true);
      std::vector<std::pair<int, std::pair<QString, QString>>> rows;
      for (const auto& [k, val] : original_.items()) {
        const QString text = val.is_string() ? QString::fromStdString(val.get<std::string>())
                                             : QString::fromStdString(val.dump());
        rows.emplace_back(std::atoi(k.c_str()), std::make_pair(QString::fromStdString(k), text));
      }
      std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
      for (const auto& row_data : rows) {
        const int row = table_->rowCount();
        table_->insertRow(row);
        table_->setItem(row, 0, new QTableWidgetItem(row_data.second.first));
        table_->setItem(row, 1, new QTableWidgetItem(row_data.second.second));
      }
    } else {
      flat_->setChecked(true);
      if (original_.is_string()) flat_amount_->setText(QString::fromStdString(original_.get<std::string>()));
    }
    update_enabled();
    resize(420, 420);
  }

  const json& result() const { return result_; }

  // Checks the entries and builds result(). Shows the reason and returns
  // false when an entry is not valid.
  bool collect() {
    error_->clear();
    if (flat_->isChecked()) {
      QString typed = flat_amount_->text();
      typed.remove(QLatin1Char('$'));
      typed.remove(QLatin1Char(','));
      typed = typed.trimmed();
      if (typed.isEmpty()) {
        result_ = json();
        return true;
      }
      try {
        const Money m = Money::parse(typed.toStdString());
        result_ = m.cents() % 100 == 0 ? std::to_string(m.cents() / 100) : m.to_string();
      } catch (const std::exception&) {
        return fail(tr("Amount: an amount in dollars, like 70000 or 70000.50."));
      }
      // Unchanged: keep the file's own text.
      if (original_.is_string() && same_money(original_.get<std::string>(), result_.get<std::string>())) {
        result_ = original_;
      }
      return true;
    }
    json out = json::object();
    std::set<int> seen;
    for (int row = 0; row < table_->rowCount(); ++row) {
      const QTableWidgetItem* yi = table_->item(row, 0);
      const QTableWidgetItem* ai = table_->item(row, 1);
      const QString yt = yi ? yi->text().trimmed() : QString();
      QString at = ai ? ai->text() : QString();
      at.remove(QLatin1Char('$'));
      at.remove(QLatin1Char(','));
      at = at.trimmed();
      if (yt.isEmpty() && at.isEmpty()) continue;  // an empty row is ignored
      bool ok = false;
      const int y = yt.toInt(&ok);
      static const QRegularExpression year_re(QStringLiteral("^\\d{4}$"));
      if (!ok || !year_re.match(yt).hasMatch() || y < 1900 || y > 2200) {
        return fail(tr("Row %1: a four-digit year like 2026.").arg(row + 1));
      }
      if (!seen.insert(y).second) return fail(tr("%1 is listed twice.").arg(y));
      if (at.isEmpty()) return fail(tr("%1: an amount is required (use 0 for none).").arg(y));
      std::string amount;
      try {
        const Money m = Money::parse(at.toStdString());
        amount = m.cents() % 100 == 0 ? std::to_string(m.cents() / 100) : m.to_string();
      } catch (const std::exception&) {
        return fail(tr("%1: an amount in dollars, like $70,000.").arg(y));
      }
      // Keep the file's own key and text for a year whose amount did not change.
      std::string key = std::to_string(y);
      if (original_.is_object()) {
        for (const auto& [k, v] : original_.items()) {
          if (std::atoi(k.c_str()) != y) continue;
          key = k;
          if (v.is_string() && same_money(v.get<std::string>(), amount)) amount = v.get<std::string>();
          break;
        }
      }
      out[key] = amount;
    }
    result_ = out.empty() ? json() : out;
    return true;
  }

 private:
  static bool same_money(const std::string& a, const std::string& b) {
    try {
      return Money::parse(a) == Money::parse(b);
    } catch (const std::exception&) {
      return false;
    }
  }

  bool fail(const QString& why) {
    error_->setText(why);
    return false;
  }

  QString next_year() const {
    int best = 0;
    for (int row = 0; row < table_->rowCount(); ++row) {
      const QTableWidgetItem* yi = table_->item(row, 0);
      bool ok = false;
      const int y = yi ? yi->text().trimmed().toInt(&ok) : 0;
      if (ok && y > best) best = y;
    }
    return best > 0 ? QString::number(best + 1) : QString();
  }

  void update_enabled() {
    const bool flat = flat_->isChecked();
    flat_amount_->setEnabled(flat);
    table_->setEnabled(!flat);
    remove_row_->setEnabled(!flat);
  }

  json original_;
  json result_;
  QRadioButton* flat_ = nullptr;
  QRadioButton* by_year_ = nullptr;
  QLineEdit* flat_amount_ = nullptr;
  QTableWidget* table_ = nullptr;
  QPushButton* add_row_ = nullptr;
  QPushButton* remove_row_ = nullptr;
  QLabel* error_ = nullptr;
};

namespace {

QDate typed_date(const QString& text) {
  for (const QString& format : {QStringLiteral("yyyy-MM-dd"), QStringLiteral("M/d/yyyy")}) {
    if (const QDate d = QDate::fromString(text.trimmed(), format); d.isValid()) return d;
  }
  return {};
}

Money typed_money(QString text) {
  text.remove(QLatin1Char('$')).remove(QLatin1Char(','));
  return Money::parse(text.trimmed().toStdString());
}

// As people write it: $900,000 and 09/05/1961. Text that isn't a value of
// its kind is left as it is.
QString friendly_value(PlanEditor::Kind kind, const QString& text) {
  if (kind == PlanEditor::Kind::Date) {
    const QDate d = typed_date(text);
    return d.isValid() ? d.toString(QStringLiteral("MM/dd/yyyy")) : text;
  }
  if (kind != PlanEditor::Kind::Money || text.trimmed().isEmpty()) return text;
  try {
    const std::int64_t cents = typed_money(text).cents();
    const std::int64_t size = cents < 0 ? -cents : cents;
    QString out = (cents < 0 ? QStringLiteral("-$") : QStringLiteral("$")) +
                  QLocale(QLocale::English, QLocale::UnitedStates).toString(static_cast<qlonglong>(size / 100));
    if (size % 100 != 0) out += QStringLiteral(".%1").arg(size % 100, 2, 10, QLatin1Char('0'));
    return out;
  } catch (const std::exception&) {
    return text;
  }
}

// The same as the file has it: 900000 and 1961-09-05.
QString plain_value(PlanEditor::Kind kind, const QString& text) {
  if (kind == PlanEditor::Kind::Date) {
    const QDate d = typed_date(text);
    return d.isValid() ? d.toString(Qt::ISODate) : text;
  }
  if (kind != PlanEditor::Kind::Money || text.trimmed().isEmpty()) return text;
  try {
    const Money m = typed_money(text);
    return QString::fromStdString(m.cents() % 100 == 0 ? std::to_string(m.cents() / 100) : m.to_string());
  } catch (const std::exception&) {
    return text;
  }
}

// Fields few plans use. The rest of each section shows at once.
bool rare_field(const QString& key) {
  static const QRegularExpression person(QStringLiteral("^people/\\d+/"));
  QString k = key;
  k.replace(person, QStringLiteral("person/"));
  for (const char* group : {"spending_guardrails/", "withdrawal_limits/", "wisconsin_credits/", "rules_growth/",
                            "capital_loss_carryover/", "estate/", "deductions/charitable_carryover/",
                            "deductions/wi_charitable_carryover/", "brokerage/planned_sales/", "person/sepp/", "person/late_spouse/",
                            "person/marketplace_"}) {
    if (k.startsWith(QLatin1String(group))) return true;
  }
  static const QSet<QString> keys = [] {
    QSet<QString> s;
    for (const char* key_ :
         {"lived_with_spouse", "survivor_filing_status", "wisconsin_exclude_conversions", "health_premium_growth",
          "ending_capital_gains_tax_rate", "heir_marginal_rate", "conversions/max_aca_income_percent",
          "deductions/medical_insurance_premiums", "deductions/growth", "deductions/wi_mortgage_interest",
          "person/blind", "person/traditional_stock_share", "person/roth_stock_share", "person/survivor_benefit_age",
          "person/rmd_applicable_age", "person/qcd_annual", "person/death_date",
          "person/defer_medicare_until_retirement", "person/medicare_start_year", "person/medicare_start_month",
          "person/rule_of_55_balance", "person/separation_year", "person/roth_contribution_basis",
          "recurring_income/other_ordinary_income", "recurring_income/adjustments",
          "recurring_income/us_government_interest", "recurring_income/tax_exempt_interest",
          "recurring_income/wi_exempt_municipal_interest", "recurring_income/short_term_capital_gains",
          "brokerage/stock_share", "brokerage/lot_method", "brokerage/harvest_losses", "brokerage/harvest_gains"}) {
      s.insert(QLatin1String(key_));
    }
    return s;
  }();
  return keys.contains(k);
}

QIcon calendar_icon() {
  QPixmap pix(32, 32);
  pix.fill(Qt::transparent);
  QPainter p(&pix);
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(QPen(QColor(0x7a, 0x86, 0x99), 2.5));  // reads on light and dark
  p.drawRoundedRect(QRectF(4, 7, 24, 21), 3, 3);
  p.drawLine(4, 14, 28, 14);
  p.drawLine(11, 3, 11, 9);
  p.drawLine(21, 3, 21, 9);
  return QIcon(pix);
}

}  // namespace

PlanEditor::PlanEditor(QWidget* parent) : QWidget(parent) {
  auto* outer = new QVBoxLayout(this);
  message_ = new QLabel(this);
  message_->setWordWrap(true);
  message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  message_->setObjectName(QStringLiteral("editor_message"));
  outer->addWidget(message_);

  tabs_ = new QTabWidget(this);
  tabs_->setObjectName(QStringLiteral("editor_tabs"));
  tabs_->setDocumentMode(true);
  tabs_->setUsesScrollButtons(true);
  outer->addWidget(tabs_, 1);

  setMinimumWidth(420);
  show_message(tr("Open a plan file to edit it."), false);
}

void PlanEditor::show_message(const QString& text, bool error) {
  message_->setText(text);
  message_->setProperty("error", error);
  message_->setStyleSheet(error ? QStringLiteral("QLabel { color: #dc3c3d; font-weight: bold; }") : QString());
}

void PlanEditor::update_dirty() {
  bool now_dirty = text_ && has_held_edits();
  if (text_ && !now_dirty) {
    for (const auto& f : fields_) {
      if (auto* line = qobject_cast<QLineEdit*>(f.widget)) {
        if (line->isReadOnly()) continue;
        if (line->text() != shown(f)) {
          now_dirty = true;
          break;
        }
      }
    }
    const int idx = selected_variant();
    if (!now_dirty && idx >= 0 && idx < variant_count()) {
      const auto& v = text_->value()["variants"][static_cast<std::size_t>(idx)];
      const QString saved_name = QString::fromStdString(v.value("name", std::string()));
      if (variant_name_ && variant_name_->text() != saved_name) {
        now_dirty = true;
      }
      if (variant_note_ && variant_note_->text() != QString::fromStdString(v.value("description", std::string()))) {
        now_dirty = true;
      }
      if (!now_dirty && variant_patch_ && variant_patch_->toPlainText() != variant_patch_saved_) {
        now_dirty = true;
      }
      if (!now_dirty) {
        for (const auto& vf : variant_fields_) {
          if (auto* line = qobject_cast<QLineEdit*>(vf.widget)) {
            if (!line->isReadOnly() && line->text() != shown_variant_field(idx, vf)) {
              now_dirty = true;
              break;
            }
          }
        }
      }
    }
  }
  if (!now_dirty && staged_mode_ && staged_baseline_ && text_ && text_->text() != *staged_baseline_) {
    now_dirty = true;
  }
  if (now_dirty != dirty_) {
    dirty_ = now_dirty;
    emit dirty_changed(dirty_);
  }
}

PlanEditor::~PlanEditor() { clear_sensitive_state(false); }

void PlanEditor::set_encryption(bool encrypted, const SecureBuffer* passphrase, KdfProfile profile) {
  encrypted_ = encrypted;
  kdf_profile_ = profile;
  if (passphrase_) {
    passphrase_->clear();
    passphrase_.reset();
  }
  if (encrypted && passphrase != nullptr) {
    passphrase_ = passphrase->clone();
  }
}

void PlanEditor::clear_sensitive_state(bool emit_signals) {
  if (text_) {
    text_->wipe();
    text_.reset();
  }
  for (std::string& s : undo_) {
    if (!s.empty()) secure_zero(s.data(), s.size());
  }
  undo_.clear();
  for (std::string& s : redo_) {
    if (!s.empty()) secure_zero(s.data(), s.size());
  }
  redo_.clear();
  if (staged_baseline_) {
    if (!staged_baseline_->empty()) secure_zero(staged_baseline_->data(), staged_baseline_->size());
    staged_baseline_.reset();
  }
  staged_mode_ = false;
  clear_held();
  if (passphrase_) {
    passphrase_->clear();
    passphrase_.reset();
  }
  filling_ = true;
  for (Field& f : fields_) {
    if (auto* le = qobject_cast<QLineEdit*>(f.widget)) clear_line_edit_secure(le);
  }
  for (VariantField& vf : variant_fields_) {
    if (auto* le = qobject_cast<QLineEdit*>(vf.widget)) clear_line_edit_secure(le);
  }
  if (magi_list_) magi_list_->clear();
  clear_line_edit_secure(magi_year_);
  clear_line_edit_secure(magi_amount_);
  if (ssa44_list_) ssa44_list_->clear();
  clear_line_edit_secure(ssa44_year_);
  if (cash_bucket_list_) cash_bucket_list_->clear();
  clear_line_edit_secure(cash_bucket_name_);
  clear_line_edit_secure(cash_bucket_balance_);
  clear_line_edit_secure(cash_bucket_rate_);
  clear_line_edit_secure(cash_bucket_accrued_);
  clear_line_edit_secure(cash_bucket_priority_);
  if (mortgage_list_) mortgage_list_->clear();
  clear_line_edit_secure(mortgage_id_);
  clear_line_edit_secure(mortgage_principal_);
  clear_line_edit_secure(mortgage_rate_);
  clear_line_edit_secure(mortgage_term_);
  if (event_list_) event_list_->clear();
  clear_line_edit_secure(event_year_);
  clear_line_edit_secure(event_label_);
  clear_line_edit_secure(event_amount_);
  clear_line_edit_secure(event_purchase_price_);
  clear_line_edit_secure(event_down_payment_);
  clear_line_edit_secure(event_closing_costs_);
  clear_line_edit_secure(event_new_mort_id_);
  clear_line_edit_secure(event_new_mort_principal_);
  clear_line_edit_secure(event_new_mort_rate_);
  clear_line_edit_secure(event_new_mort_term_);
  clear_line_edit_secure(event_sale_price_);
  clear_line_edit_secure(event_adjusted_basis_);
  clear_line_edit_secure(event_selling_costs_);
  clear_line_edit_secure(event_linked_mort_id_);
  if (variant_list_) variant_list_->clear();
  clear_line_edit_secure(variant_name_);
  clear_line_edit_secure(variant_note_);
  if (variant_patch_) variant_patch_->clear();
  variant_patch_saved_.clear();
  filling_ = false;
  tabs_->setEnabled(false);
  dirty_ = false;
  if (emit_signals) {
    emit dirty_changed(false);
    emit undo_changed();
  }
}

std::optional<std::string> PlanEditor::seal_dirty_fields_for_lock() const {
  if (!dirty_ || !encrypted_ || !passphrase_) return std::nullopt;
  nlohmann::json draft = nlohmann::json::object();
  nlohmann::json field_map = nlohmann::json::object();
  for (const Field& f : fields_) {
    if (auto* le = qobject_cast<QLineEdit*>(f.widget); le != nullptr && le->text() != shown(f)) {
      field_map[f.key.toStdString()] = le->text().toStdString();
    }
  }
  for (const auto& [key, typed] : held_) field_map[key.toStdString()] = typed.toStdString();
  if (field_map.empty()) return std::nullopt;
  draft["fields"] = std::move(field_map);
  std::string raw = draft.dump();
  SecureBuffer buf = SecureBuffer::take_string(raw);
  std::string env = encrypt_plan_text(buf.as_string_view(), *passphrase_, kdf_profile_);
  buf.clear();
  return env;
}

void PlanEditor::restore_dirty_fields_from_lock(const std::string& envelope, const SecureBuffer& passphrase) {
  SecureBuffer buf = decrypt_plan_text(envelope, passphrase);
  nlohmann::json draft = parse_plan_json(buf, true);
  buf.clear();
  if (!draft.is_object() || !draft.contains("fields") || !draft["fields"].is_object()) return;
  for (auto it = draft["fields"].begin(); it != draft["fields"].end(); ++it) {
    if (!it.value().is_string()) continue;
    if (Field* f = field(QString::fromStdString(it.key())); f != nullptr) {
      if (auto* le = qobject_cast<QLineEdit*>(f->widget)) {
        le->setText(QString::fromStdString(it.value().get<std::string>()));
      } else {  // a choice held for the fields it needs
        held_[f->key] = QString::fromStdString(it.value().get<std::string>());
      }
    }
  }
  if (!held_.empty()) {
    // fill() would put the saved text back in the line edits, so set the
    // held choices here.
    for (const auto& [key, typed] : held_) {
      const Field* f = field(key);
      if (auto* combo = f ? qobject_cast<QComboBox*>(f->widget) : nullptr) {
        combo->setCurrentIndex(static_cast<int>(f->choices.indexOf(typed)));
      }
    }
    show_needs();
    show_held_message();
  }
  update_dirty();
}

void PlanEditor::load(const QString& path) {
  bool was_encrypted = false;
  SecureBuffer content_buf;
  try {
    content_buf = read_plan_file(QFile::encodeName(path).toStdString(),
                                 passphrase_ ? &*passphrase_ : nullptr, &was_encrypted);
  } catch (const std::exception& e) {
    path_ = path;
    if (text_) text_->wipe();
    text_.reset();
    tabs_->setEnabled(false);
    show_message(tr("Cannot read %1: %2").arg(QFileInfo(path).fileName(), QString::fromUtf8(e.what())), true);
    update_dirty();
    return;
  }
  if (path == path_ && text_ && content_buf.as_string_view() == text_->text()) {
    content_buf.clear();
    return;  // ours, or unchanged
  }
  if (staged_mode_ && path == path_ && staged_baseline_ && content_buf.as_string_view() == *staged_baseline_) {
    content_buf.clear();
    return;  // keep in-memory staged edits while modal dialog is open
  }
  path_ = path;
  encrypted_ = was_encrypted;
  clear_held();
  try {
    std::string content_str(content_buf.as_string_view());
    content_buf.clear();
    auto next = std::make_unique<JsonText>(std::move(content_str));
    if (!next->value().is_object()) throw JsonTextError("the plan file is not a JSON object");
    const int people = next->value().contains("people") && next->value()["people"].is_array()
                           ? static_cast<int>(next->value()["people"].size())
                           : 0;
    const json& doc = next->value();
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
    tabs_->setEnabled(true);
    fill();
    show_message(tr("Editing %1.").arg(QFileInfo(path).fileName()), false);
  } catch (const std::exception& e) {
    if (text_) text_->wipe();
    text_.reset();
    tabs_->setEnabled(false);
    if (encrypted_) {
      show_message(tr("The decrypted plan is not valid JSON, so the form is off until it is fixed."), true);
    } else {
      show_message(tr("The file is not valid JSON, so the form is off until it is fixed. %1")
                       .arg(friendly_error(QString::fromUtf8(e.what()))),
                   true);
    }
    update_dirty();
  }
}

void PlanEditor::build() {
  const int prev_tab = tabs_->currentIndex();
  while (tabs_->count() > 0) {
    QWidget* w = tabs_->widget(0);
    tabs_->removeTab(0);
    delete w;
  }
  fields_.clear();
  variant_fields_.clear();
  magi_list_ = nullptr;
  magi_year_ = nullptr;
  magi_amount_ = nullptr;
  magi_filing_ = nullptr;
  magi_lived_ = nullptr;
  lived_label_ = nullptr;
  magi_remove_ = nullptr;
  ssa44_list_ = nullptr;
  ssa44_year_ = nullptr;
  ssa44_add_ = nullptr;
  ssa44_remove_ = nullptr;
  cash_bucket_list_ = nullptr;
  cash_bucket_name_ = nullptr;
  cash_bucket_balance_ = nullptr;
  cash_bucket_rate_ = nullptr;
  cash_bucket_tax_ = nullptr;
  cash_bucket_state_exempt_ = nullptr;
  cash_bucket_accrued_ = nullptr;
  cash_bucket_priority_ = nullptr;
  cash_bucket_exclude_ = nullptr;
  cash_bucket_remove_ = nullptr;
  brokerage_remove_ = nullptr;
  mortgage_list_ = nullptr;
  mortgage_id_ = nullptr;
  mortgage_principal_ = nullptr;
  mortgage_rate_ = nullptr;
  mortgage_term_ = nullptr;
  mortgage_remove_ = nullptr;
  event_list_ = nullptr;
  event_year_ = nullptr;
  event_label_ = nullptr;
  event_kind_ = nullptr;
  event_amount_ = nullptr;
  event_dest_ = nullptr;
  event_purchase_price_ = nullptr;
  event_down_payment_ = nullptr;
  event_closing_costs_ = nullptr;
  event_new_mort_id_ = nullptr;
  event_new_mort_principal_ = nullptr;
  event_new_mort_rate_ = nullptr;
  event_new_mort_term_ = nullptr;
  event_sale_price_ = nullptr;
  event_adjusted_basis_ = nullptr;
  event_selling_costs_ = nullptr;
  event_primary_res_ = nullptr;
  event_sec121_ = nullptr;
  event_linked_mort_id_ = nullptr;
  event_update_ = nullptr;
  event_remove_ = nullptr;
  variant_list_ = nullptr;
  variant_add_ = nullptr;
  variant_dup_ = nullptr;
  variant_remove_ = nullptr;
  variant_base_ = nullptr;
  variant_box_ = nullptr;
  variant_name_ = nullptr;
  variant_note_ = nullptr;
  variant_patch_ = nullptr;
  variant_patch_apply_ = nullptr;
  variant_patch_revert_ = nullptr;

  QVBoxLayout* plan_layout = nullptr;
  QWidget* plan_tab = make_scroll_tab(tabs_, &plan_layout);
  build_plan_tab(plan_layout);
  const int plan_idx = tabs_->addTab(plan_tab, tr("Plan"));
  tabs_->setTabToolTip(
      plan_idx,
      tr("Core plan years, filing status, state tax rules (WI, AZ, FL, TN, TX), returns, spending, Roth "
         "conversions, withdrawal limits, deductions, cash buckets, MAGI history, and Form SSA-44 overrides."));

  QVBoxLayout* people_layout = nullptr;
  QWidget* people_tab = make_scroll_tab(tabs_, &people_layout);
  build_people_tab(people_layout);
  const int people_idx = tabs_->addTab(people_tab, tr("People"));
  tabs_->setTabToolTip(
      people_idx,
      tr("Birth dates, retirement and death dates, starting Traditional and Roth balances, Social Security, "
         "Medicare, workplace wages and 401(k) contributions, and pre-59½ withdrawal rules (Rule of 55, "
         "72(t) SEPP, and Roth contribution basis)."));

  QVBoxLayout* income_layout = nullptr;
  QWidget* income_tab = make_scroll_tab(tabs_, &income_layout);
  build_income_tab(income_layout);
  const int income_idx = tabs_->addTab(income_tab, tr("Income"));
  tabs_->setTabToolTip(
      income_idx,
      tr("Recurring annual income outside Social Security and account withdrawals: pensions, annuities, wages, "
         "adjustments to income, taxable/U.S. government/municipal interest, dividends, and realized capital gains."));

  QVBoxLayout* brokerage_layout = nullptr;
  QWidget* brokerage_tab = make_scroll_tab(tabs_, &brokerage_layout);
  build_brokerage_tab(brokerage_layout);
  const int brokerage_idx = tabs_->addTab(brokerage_tab, tr("Brokerage"));
  tabs_->setTabToolTip(
      brokerage_idx,
      tr("Taxable brokerage account market value, cost basis, dividend yield, qualified share, price return, "
         "step-up in basis at death, and planned annual sales."));

  QVBoxLayout* events_layout = nullptr;
  QWidget* events_tab = make_scroll_tab(tabs_, &events_layout);
  build_events_tab(events_layout);
  const int events_idx = tabs_->addTab(events_tab, tr("Real Estate && Events"));
  tabs_->setTabToolTip(
      events_idx,
      tr("Pre-existing mortgages and year-specific life events: home purchases, home sales (IRC § 121 "
         "primary-residence exclusion), mortgage payoffs, one-off expenses or inflows, and cash-to-brokerage transfers."));

  QVBoxLayout* variants_layout = nullptr;
  QWidget* variants_tab = make_scroll_tab(tabs_, &variants_layout);
  build_variants_tab(variants_layout);
  const int variants_idx = tabs_->addTab(variants_tab, tr("Variants"));
  tabs_->setTabToolTip(
      variants_idx,
      tr("Create and edit scenario variants (the base plan with some things changed) to compare strategies "
         "side by side in the Compare tab."));

  build_more_options();
  if (prev_tab >= 0 && prev_tab < tabs_->count()) {
    tabs_->setCurrentIndex(prev_tab);
  }
}

QFormLayout* PlanEditor::add_section(QVBoxLayout* layout, QWidget* parent, const QString& title) {
  auto* box = new QGroupBox(title, parent);
  auto* form = new QFormLayout(box);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  layout->addWidget(box);
  return form;
}

void PlanEditor::build_plan_tab(QVBoxLayout* layout) {
  QWidget* parent = layout->parentWidget();

  QFormLayout* plan = add_section(layout, parent, tr("Plan"));
  add(plan, parent, tr("Name"), QStringLiteral("name"), Kind::Text, true, tr("Shown when comparing with the variants"));
  add(plan, parent, tr("Notes"), QStringLiteral("description"), Kind::Text, true,
      tr("Your own note about this plan, shown on the Summary"));
  add(plan, parent, tr("First year"), QStringLiteral("start_year"), Kind::Year, false,
      tr("First four-digit calendar year of the projection (e.g. 2026). Starting balances are as of December 31 of the prior year."));
  add(plan, parent, tr("Last year"), QStringLiteral("end_year"), Kind::Year, false,
      tr("Final four-digit calendar year of the projection (e.g. 2055). Must be on or after First year."));
  add(plan, parent, tr("Filing status"), QStringLiteral("filing_status"), Kind::Choice, false,
      tr("Federal tax filing status: the one on your tax return. Determines tax brackets, standard deduction, IRMAA tiers, and ACA thresholds."),
      {QStringLiteral("single"), QStringLiteral("mfj"), QStringLiteral("mfs"), QStringLiteral("hoh"),
       QStringLiteral("qss")});
  add(plan, parent, tr("Lived with spouse (MFS only)"), QStringLiteral("lived_with_spouse"), Kind::Flag, true,
      tr("Lived with spouse only applies to Married Filing Separately: it records whether you lived with your "
         "spouse at any time during the year, which affects Social Security taxation and IRMAA. It is enabled only "
         "when Filing status is Married filing separately. Leave it (not set) for other filing statuses; switching "
         "Filing status away from it clears it automatically."),
      {QString(), QStringLiteral("true"), QStringLiteral("false")});
  if (auto* lived = qobject_cast<QComboBox*>(fields_.back().widget)) {
    lived->setAttribute(Qt::WA_AlwaysShowToolTips, true);
    if (auto* form_label = qobject_cast<QLabel*>(plan->labelForField(lived))) {
      lived_label_ = form_label;
      form_label->setToolTip(lived->toolTip());
    }
  }
  add(plan, parent, tr("Survivor filing status"), QStringLiteral("survivor_filing_status"), Kind::Choice, true,
      tr("After a death in a joint plan: Single (default) or Qualifying surviving spouse"),
      {QString(), QStringLiteral("single"), QStringLiteral("qss")});
  add(plan, parent, tr("State"), QStringLiteral("state"), Kind::Choice, true,
      tr("The state you pay income tax to. Leave it (not set) for federal tax only, or when your state is not listed."),
      {QString(), QStringLiteral("us-wi"), QStringLiteral("us-az"), QStringLiteral("us-fl"), QStringLiteral("us-tn"),
       QStringLiteral("us-tx")});
  add(plan, parent, tr("WI exclude conversions"), QStringLiteral("wisconsin_exclude_conversions"), Kind::Flag, true,
      tr("If true, Roth conversions do not count toward Wisconsin's retirement income subtraction"),
      {QString(), QStringLiteral("true"), QStringLiteral("false")});
  add(plan, parent, tr("Investment return %"), QStringLiteral("investment_return"), Kind::Rate, true,
      tr("Annual return on the retirement accounts"));
  add(plan, parent, tr("Social Security COLA %"), QStringLiteral("ss_cola"), Kind::Rate, true,
      tr("Assumed annual Social Security COLA for years with no published figure"));
  add(plan, parent, tr("Health premium growth %"), QStringLiteral("health_premium_growth"), Kind::Rate, true,
      tr("Annual growth of Marketplace health insurance premiums (required with Marketplace coverage)"));
  add(plan, parent, tr("Inflation %"), QStringLiteral("inflation"), Kind::Rate, true,
      tr("Taken out for start-year dollars; changes nothing else"));

  QFormLayout* money = add_section(layout, parent, tr("Spending and cash"));
  add(money, parent, tr("Spending"), QStringLiteral("spending"), Kind::Money, true,
      tr("After-tax spending in first-year dollars. Empty: taxes are only reported"));
  add(money, parent, tr("Spending growth %"), QStringLiteral("spending_growth"), Kind::Rate, true,
      tr("Annual percentage rate that after-tax spending grows each year (e.g. 2.5 for 2.5%). Leave empty for 0%."));
  add(money, parent, tr("Guardrail band %"), QStringLiteral("spending_guardrails/band"), Kind::Rate, true,
      tr("Spending guardrails: from the second year, spending over all the accounts at the start of the year is "
         "compared with the first year's rate. More than this share above it (20 for 20%), spending is cut by the "
         "adjustment; more than this share below it, raised. Empty: 20 if any guardrail field is set"));
  add(money, parent, tr("Guardrail adjustment %"), QStringLiteral("spending_guardrails/adjustment"), Kind::Rate, true,
      tr("How much a guardrail cuts or raises spending (10 for 10%); the new amount grows from then on. "
         "Empty: 10 if any guardrail field is set"));
  add(money, parent, tr("No raise after a loss"), QStringLiteral("spending_guardrails/no_raise_after_loss"),
      Kind::Flag, true, tr("Spending doesn't grow in a year after one with a negative investment return"),
      {QString(), QStringLiteral("true"), QStringLiteral("false")});
  add(money, parent, tr("Cash balance"), QStringLiteral("cash_balance"), Kind::Money, true,
      tr("Starting taxable cash balance in dollars on December 31 before First year (leave empty if using named Cash buckets below)."));
  add(money, parent, tr("Cash return %"), QStringLiteral("cash_return"), Kind::Rate, true,
      tr("Annual interest yield percentage earned on the single Cash balance (e.g. 4 for 4%), taxed as ordinary interest. Leave empty for 0%."));
  add(money, parent, tr("Withdrawal order"), QStringLiteral("withdrawal_order"), Kind::Choice, true,
      tr("What pays spending first after income and cash. Empty: brokerage first"),
      {QString(), QStringLiteral("brokerage_first"), QStringLiteral("traditional_first")});
  add(money, parent, tr("Tax rate on traditional money left %"), QStringLiteral("ending_traditional_tax_rate"),
      Kind::Rate, true, tr("For the after-tax ending value"));
  add(money, parent, tr("Tax rate on brokerage gains left %"), QStringLiteral("ending_capital_gains_tax_rate"),
      Kind::Rate, true, tr("Assumed tax rate on unrealized brokerage gains at the end (empty: 0%, step-up at death)"));
  add(money, parent, tr("Heir marginal tax rate %"), QStringLiteral("heir_marginal_rate"), Kind::Rate, true,
      tr("The income tax rate your heirs would pay on money they inherit from a traditional IRA or 401(k). "
         "Under the SECURE Act and SECURE 2.0, most heirs who are not a spouse must empty an inherited "
         "traditional account within 10 years of the death, and what they take out is taxed as their ordinary "
         "income. RetireTier uses this rate to show the after-tax estate to heirs: inherited Roth money is "
         "tax-free, and taxable brokerage gets a step-up in basis at death. Empty: 24%."));

  QFormLayout* conv = add_section(layout, parent, tr("Roth conversions"));
  add(conv, parent, tr("Strategy"), QStringLiteral("conversions/strategy"), Kind::Choice, true,
      tr("Fill a tax bracket converts each year up to the top of the bracket below. Fixed amounts by year are edited in the plan file"),
      {QString(), QStringLiteral("none"), QStringLiteral("fill_bracket"), QStringLiteral("fixed")});
  add(conv, parent, tr("Fill up to bracket %"), QStringLiteral("conversions/fill_rate"), Kind::Rate, true,
      tr("Target federal marginal tax bracket percentage to fill with Roth conversions each year (e.g. 22 or 24) when Strategy is Fill a tax bracket."));
  add(conv, parent, tr("From year"), QStringLiteral("conversions/first_year"), Kind::Year, true,
      tr("First four-digit calendar year to perform Roth conversions (leave empty to start in First year)."));
  add(conv, parent, tr("Through year"), QStringLiteral("conversions/last_year"), Kind::Year, true,
      tr("Last four-digit calendar year to perform Roth conversions (leave empty to continue through Last year)."));
  add(conv, parent, tr("Stay within IRMAA tier"), QStringLiteral("conversions/max_irmaa_tier"), Kind::Integer, true,
      tr("0 is no surcharge"));
  add(conv, parent, tr("Keep income under % of poverty line"), QStringLiteral("conversions/max_aca_income_percent"),
      Kind::Integer, true, tr("For the premium tax credit, e.g. 400"));

  QFormLayout* wlim = add_section(layout, parent, tr("Withdrawal limits"));
  add(wlim, parent, tr("Max bracket rate %"), QStringLiteral("withdrawal_limits/max_bracket_rate"), Kind::Rate, true,
      tr("Hold brokerage sales and traditional withdrawals within this federal bracket; Roth covers the rest"));
  add(wlim, parent, tr("Max IRMAA tier"), QStringLiteral("withdrawal_limits/max_irmaa_tier"), Kind::Integer, true,
      tr("0 is no surcharge"));
  add(wlim, parent, tr("Max ACA % of poverty line"), QStringLiteral("withdrawal_limits/max_aca_income_percent"),
      Kind::Integer, true, tr("At least 100 (e.g. 400 keeps the premium tax credit)"));

  // Deductions: federal Schedule A (itemizing when it beats the standard
  // deduction) and Wisconsin's credits. A file from before `deductions`
  // keeps them in wisconsin_credits, and they are edited there.
  const QString each_year = tr("In the first year, grown each year; amounts by year are set with \"By year...\"");
  const QString ded_at = legacy_deductions_ ? QStringLiteral("wisconsin_credits/") : QStringLiteral("deductions/");
  QFormLayout* ded = add_section(layout, parent, tr("Deductions"));
  add(ded, parent, tr("Medical expenses"), ded_at + QStringLiteral("medical_expenses"), Kind::Money, true,
      tr("Before the 7.5%-of-AGI floor: out-of-pocket costs. Medicare Part B premiums, IRMAA and Marketplace "
         "premiums are added by the plan. ") +
          each_year, {}, true);
  if (!legacy_deductions_) {
    add(ded, parent, tr("Insurance premiums"), QStringLiteral("deductions/medical_insurance_premiums"), Kind::Money,
        true,
        tr("Part D, Medigap, dental and vision premiums you pay (not long-term care): medical expenses "
           "federally, and Wisconsin subtracts them. ") +
            each_year, {}, true);
  }
  add(ded, parent, tr("Property tax"), ded_at + QStringLiteral("property_tax"), Kind::Money, true,
      tr("Real estate taxes, deducted with the state income tax up to the SALT limit; Wisconsin's school "
         "property tax and homestead credits count them on the home. ") +
          each_year, {}, true);
  add(ded, parent, tr("Mortgage interest"), ded_at + QStringLiteral("mortgage_interest"), Kind::Money, true, each_year, {}, true);
  add(ded, parent, tr("Gifts to charity"), ded_at + QStringLiteral("charitable_gifts"), Kind::Money, true,
      tr("Cash to public charities; not QCDs. Without itemizing, up to $1,000 ($2,000 joint) is deducted. ") +
          each_year, {}, true);
  if (!legacy_deductions_) {
    // One row per contribution year the carryover can come from: the 5
    // before start_year, oldest first (IRC 170(d)(1)(A)).
    for (int back = 5; back >= 1; --back) {
      add(ded, parent, tr("Carryover, %1 years back").arg(back),
          QStringLiteral("deductions/charitable_carryover/back%1").arg(back), Kind::Money, true,
          tr("Cash gifts made that year that your last return carries over (not yet deducted). Not grown; "
             "used oldest first, and what is left after 5 years expires. The rows follow the first year; a "
             "year more than 5 before it is refused."));
      fields_.back().years_before_start = back;
    }
  }
  add(ded, parent, tr("Growth %"), ded_at + QStringLiteral("growth"), Kind::Rate, true,
      legacy_deductions_ ? tr("Empty: the spending growth. Also grows rent") : tr("Empty: the spending growth"));

  QFormLayout* wi = add_section(layout, parent, tr("Wisconsin credits"));
  add(wi, parent, tr("Rent includes heat"), QStringLiteral("wisconsin_credits/rent_includes_heat"), Kind::Flag, true,
      tr("Needed with rent: the credits count 20% of rent with heat, 25% without"),
      {QString(), QStringLiteral("true"), QStringLiteral("false")});
  add(wi, parent, tr("Rent"), QStringLiteral("wisconsin_credits/rent"), Kind::Money, true,
      tr("For the school property tax and homestead credits. ") + each_year, {}, true);
  if (!legacy_deductions_) {
    add(wi, parent, tr("Growth %"), QStringLiteral("wisconsin_credits/growth"), Kind::Rate, true,
        tr("Of rent. Empty: the spending growth"));
    add(wi, parent, tr("WI mortgage interest"), QStringLiteral("deductions/wi_mortgage_interest"), Kind::Money, true,
        tr("When Wisconsin allows a different amount: from 2026 it uses the IRC as of 2022, with interest on "
           "up to $1,000,000 of home purchase debt and $100,000 of home equity debt (federal: $750,000, no "
           "home equity), and no mortgage insurance premiums. Empty: the mortgage interest above. Grown with "
           "the deductions. Needs Wisconsin as the state."),
        {}, true);
    // Wisconsin's own gift carryover (deductions.wi_charitable_carryover):
    // its limits differ, so its carryover can. Not in the file, it is the
    // federal one, shown greyed; the first change copies that in.
    for (int back = 5; back >= 1; --back) {
      add(wi, parent, tr("WI carryover, %1 years back").arg(back),
          QStringLiteral("deductions/wi_charitable_carryover/back%1").arg(back), Kind::Money, true,
          tr("Gifts from that year that your last Wisconsin return carries over (Schedule I: 50% of AGI, no "
             "0.5% floor). Greyed: the federal carryover, used until you change a year here; then every "
             "year is Wisconsin's own. Needs Wisconsin as the state."));
      fields_.back().years_before_start = back;
      fields_.back().wisconsin = true;
    }
  }

  QFormLayout* rg = add_section(layout, parent, tr("Projected rules growth"));
  add(rg, parent, tr("CPI-U %"), QStringLiteral("rules_growth/cpi_u"), Kind::Rate, true,
      tr("Grows IRMAA brackets and other CPI-U indexed amounts"));
  add(rg, parent, tr("Chained CPI-U %"), QStringLiteral("rules_growth/chained_cpi_u"), Kind::Rate, true,
      tr("Grows federal tax brackets and standard deduction"));
  add(rg, parent, tr("Part B premium %"), QStringLiteral("rules_growth/part_b_premium"), Kind::Rate, true,
      tr("Annual growth of Medicare Part B standard premium and IRMAA surcharges"));
  add(rg, parent, tr("AWI %"), QStringLiteral("rules_growth/awi"), Kind::Rate, true,
      tr("National average wage index growth"));
  add(rg, parent, tr("Part D premium %"), QStringLiteral("rules_growth/part_d_premium"), Kind::Rate, true,
      tr("Annual growth of Part D IRMAA surcharges"));

  QFormLayout* clc = add_section(layout, parent, tr("Capital loss carryovers"));
  add(clc, parent, tr("Federal short-term"), QStringLiteral("capital_loss_carryover/short_term"), Kind::Money, true,
      tr("Positive amount carried into the first year (Schedule D)"));
  add(clc, parent, tr("Federal long-term"), QStringLiteral("capital_loss_carryover/long_term"), Kind::Money, true,
      tr("Positive federal long-term capital loss carryover in dollars carried into First year (Schedule D)."));
  add(clc, parent, tr("Wisconsin short-term"), QStringLiteral("capital_loss_carryover/wi_short_term"), Kind::Money,
      true, tr("Positive Wisconsin short-term capital loss carryover in dollars carried into First year (Schedule WD)."));
  add(clc, parent, tr("Wisconsin long-term"), QStringLiteral("capital_loss_carryover/wi_long_term"), Kind::Money, true,
      tr("Positive Wisconsin long-term capital loss carryover in dollars carried into First year (Schedule WD)."));

  // The federal estate tax: what the estate holds beyond the plan's
  // accounts, and its deductions.
  QFormLayout* estate = add_section(layout, parent, tr("Estate"));
  add(estate, parent, tr("Other assets"), QStringLiteral("estate/other_assets"), Kind::Money, true,
      tr("For the estate tax only: a home, life insurance and other property, net of debts, in the "
         "first year. The plan doesn't spend or tax it"));
  add(estate, parent, tr("Other assets growth %"), QStringLiteral("estate/growth"), Kind::Rate, true, tr("Empty: 0"));
  if (people_ == 1) {
    add(estate, parent, tr("Spouse's unused estate exclusion"), QStringLiteral("estate/unused_exclusion_from_spouse"),
        Kind::Money, true,
        tr("From a spouse who died before the first year, as elected on their estate tax return (Form 706)"));
  }
  add(estate, parent, tr("Debts and expenses"), QStringLiteral("estate/debts_and_expenses"), Kind::Money, true,
      tr("Deducted from the estate (IRC 2053): funeral and administration expenses and debts not already netted "
         "out of Other assets, in first-year dollars, grown with spending growth"));
  add(estate, parent, tr("Charitable bequest"), QStringLiteral("estate/charitable_bequest"), Kind::Money, true,
      tr("A fixed amount left to charity, deducted from the estate (IRC 2055), in first-year dollars, grown with "
         "spending growth"));
  add(estate, parent, tr("Charitable share %"), QStringLiteral("estate/charitable_share"), Kind::Rate, true,
      tr("A share of what is left after debts, expenses and the fixed bequest, left to charity (IRC 2055). "
         "Empty: 0"));

  // Named cash buckets (mutually exclusive with cash_balance/cash_return).
  auto* cb_box = new QGroupBox(tr("Cash buckets"), parent);
  auto* cb_v = new QVBoxLayout(cb_box);
  auto* cb_intro = new QLabel(
      tr("Named cash buckets with per-bucket tax treatment, withdrawal priority, ring-fencing "
         "(exclude from automatic withdrawals), and Series I bond federal interest deferral. "
         "Adding a bucket replaces single cash_balance / cash_return."),
      cb_box);
  cb_intro->setWordWrap(true);
  cb_intro->setEnabled(false);
  cb_v->addWidget(cb_intro);
  cash_bucket_list_ = new QListWidget(cb_box);
  cash_bucket_list_->setObjectName(QStringLiteral("cash_bucket_list"));
  cash_bucket_list_->setToolTip(tr("Configured named cash buckets. Select a bucket to edit or remove it."));
  cash_bucket_list_->setMaximumHeight(96);
  cb_v->addWidget(cash_bucket_list_);
  auto* cb_form = new QFormLayout();
  cb_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  cash_bucket_name_ = new QLineEdit(cb_box);
  cash_bucket_name_->setObjectName(QStringLiteral("cash_bucket_name"));
  cash_bucket_name_->setPlaceholderText(tr("e.g. House Fund"));
  cash_bucket_name_->setToolTip(tr("Unique name identifying this cash bucket (e.g. Emergency Fund or Treasury Ladder)."));
  cash_bucket_balance_ = new QLineEdit(cb_box);
  cash_bucket_balance_->setObjectName(QStringLiteral("cash_bucket_balance"));
  cash_bucket_balance_->setPlaceholderText(tr("e.g. 50000"));
  cash_bucket_balance_->setToolTip(tr("Starting balance of this cash bucket in dollars on December 31 before First year."));
  cash_bucket_rate_ = new QLineEdit(cb_box);
  cash_bucket_rate_->setObjectName(QStringLiteral("cash_bucket_rate"));
  cash_bucket_rate_->setPlaceholderText(tr("e.g. 4 (for 4%)"));
  cash_bucket_rate_->setToolTip(tr("Annual interest yield percentage earned on this cash bucket (e.g. 4 for 4%)."));
  cash_bucket_tax_ = new QComboBox(cb_box);
  cash_bucket_tax_->setObjectName(QStringLiteral("cash_bucket_tax"));
  cash_bucket_tax_->setToolTip(
      tr("How this bucket's interest is taxed: ordinary (federal and state), Treasury (no state tax), "
         "municipal (no federal tax, but it counts for IRMAA and Social Security), or I bond (federal tax when redeemed)."));
  for (const QString& c : {QStringLiteral("ordinary"), QStringLiteral("treasury"), QStringLiteral("municipal"),
                           QStringLiteral("i_bond")}) {
    cash_bucket_tax_->addItem(choice_label(c), c);
  }
  cash_bucket_state_exempt_ = new QCheckBox(tr("In-state municipal (tax-exempt)"), cb_box);
  cash_bucket_state_exempt_->setToolTip(tr("In-state municipal (state tax-exempt)"));
  cash_bucket_state_exempt_->setObjectName(QStringLiteral("cash_bucket_state_exempt"));
  cash_bucket_state_exempt_->setEnabled(false);
  cash_bucket_accrued_ = new QLineEdit(cb_box);
  cash_bucket_accrued_->setObjectName(QStringLiteral("cash_bucket_accrued"));
  cash_bucket_accrued_->setPlaceholderText(tr("0 (optional I-bond accrued interest)"));
  cash_bucket_accrued_->setToolTip(
      tr("Prior deferred Series I bond interest in dollars already accrued before First year (taxed federally when redeemed; state tax-exempt)."));
  cash_bucket_accrued_->setEnabled(false);
  cash_bucket_priority_ = new QLineEdit(cb_box);
  cash_bucket_priority_->setObjectName(QStringLiteral("cash_bucket_priority"));
  cash_bucket_priority_->setPlaceholderText(tr("0 (lower drawn first)"));
  cash_bucket_priority_->setToolTip(
      tr("Whole-number withdrawal priority for spending shortfalls: lower numbers are drawn first (default 0)."));
  cash_bucket_exclude_ = new QCheckBox(tr("Ring-fence from withdrawals"), cb_box);
  cash_bucket_exclude_->setToolTip(tr("Exclude from automatic withdrawals (ring-fence)"));
  cash_bucket_exclude_->setObjectName(QStringLiteral("cash_bucket_exclude"));
  cb_form->addRow(tr("Name"), cash_bucket_name_);
  cb_form->addRow(tr("Balance"), cash_bucket_balance_);
  cb_form->addRow(tr("Interest rate %"), cash_bucket_rate_);
  cb_form->addRow(tr("Tax treatment"), cash_bucket_tax_);
  cb_form->addRow(cash_bucket_state_exempt_);  // spans both columns so the label column does not widen the dock
  cb_form->addRow(tr("Accrued interest (I-bond)"), cash_bucket_accrued_);
  cb_form->addRow(tr("Withdrawal priority"), cash_bucket_priority_);
  cb_form->addRow(cash_bucket_exclude_);  // spans both columns so the label column does not widen the dock
  cb_v->addLayout(cb_form);
  auto* cb_btns = new QHBoxLayout();
  auto* cb_save = new QPushButton(tr("Add / Update bucket"), cb_box);
  cb_save->setObjectName(QStringLiteral("cash_bucket_save"));
  cb_save->setToolTip(tr("Add a new named cash bucket or update the bucket with the matching Name."));
  cash_bucket_remove_ = new QPushButton(tr("Remove bucket"), cb_box);
  cash_bucket_remove_->setObjectName(QStringLiteral("cash_bucket_remove"));
  cash_bucket_remove_->setToolTip(tr("Remove the selected cash bucket from the plan."));
  cb_btns->addWidget(cb_save);
  cb_btns->addWidget(cash_bucket_remove_);
  cb_btns->addStretch(1);
  cb_v->addLayout(cb_btns);
  layout->addWidget(cb_box);

  const auto sync_cb_controls = [this]() {
    if (!cash_bucket_tax_) return;
    const QString tt = cash_bucket_tax_->currentData().toString();
    const bool is_muni = (tt == QStringLiteral("municipal"));
    const bool is_ibond = (tt == QStringLiteral("i_bond"));
    if (cash_bucket_state_exempt_) {
      cash_bucket_state_exempt_->setEnabled(is_muni);
      if (!is_muni) cash_bucket_state_exempt_->setChecked(false);
    }
    if (cash_bucket_accrued_) {
      cash_bucket_accrued_->setEnabled(is_ibond);
      if (!is_ibond) cash_bucket_accrued_->clear();
    }
  };
  connect(cash_bucket_tax_, &QComboBox::currentTextChanged, this, [sync_cb_controls](const QString&) { sync_cb_controls(); });
  connect(cash_bucket_list_, &QListWidget::currentRowChanged, this, [this, sync_cb_controls](int row) {
    if (filling_ || !text_ || row < 0) return;
    if (!text_->value().contains("cash_buckets") || !text_->value()["cash_buckets"].is_array()) return;
    const auto& arr = text_->value()["cash_buckets"];
    if (static_cast<std::size_t>(row) >= arr.size()) return;
    const auto& b = arr[static_cast<std::size_t>(row)];
    if (!b.is_object()) return;
    cash_bucket_name_->setText(QString::fromStdString(b.value("name", std::string())));
    auto str_field = [&](const char* k) -> QString {
      if (!b.contains(k) || b[k].is_null()) return {};
      return QString::fromStdString(b[k].is_string() ? b[k].get<std::string>() : b[k].dump());
    };
    cash_bucket_balance_->setText(str_field("balance"));
    const QString rate_raw = str_field("interest_rate");
    cash_bucket_rate_->setText(rate_raw.isEmpty() ? QString() : rate_to_percent(rate_raw));
    const QString tt = QString::fromStdString(b.value("tax_treatment", std::string("ordinary")));
    const int ti = cash_bucket_tax_->findData(tt);
    if (ti >= 0) cash_bucket_tax_->setCurrentIndex(ti);
    sync_cb_controls();
    cash_bucket_state_exempt_->setChecked(b.value("state_tax_exempt", false));
    cash_bucket_accrued_->setText(str_field("accrued_interest"));
    cash_bucket_priority_->setText(QString::number(b.value("withdrawal_priority", 0)));
    cash_bucket_exclude_->setChecked(b.value("exclude_from_withdrawals", false));
  });
  connect(cb_save, &QPushButton::clicked, this, [this] {
    int prio = 0;
    const QString pt = cash_bucket_priority_->text().trimmed();
    if (!pt.isEmpty()) {
      bool ok = false;
      prio = pt.toInt(&ok);
      if (!ok) {
        show_message(tr("Withdrawal priority: a whole number."), true);
        return;
      }
    }
    set_cash_bucket(cash_bucket_name_->text(), cash_bucket_balance_->text(), cash_bucket_rate_->text(),
                    cash_bucket_tax_->currentData().toString(), cash_bucket_state_exempt_->isChecked(), prio,
                    cash_bucket_exclude_->isChecked(), cash_bucket_accrued_->text());
  });
  connect(cash_bucket_remove_, &QPushButton::clicked, this, [this] {
    QString name;
    if (QListWidgetItem* item = cash_bucket_list_->currentItem()) {
      name = item->data(Qt::UserRole).toString();
    } else {
      name = cash_bucket_name_->text().trimmed();
    }
    if (!name.isEmpty()) remove_cash_bucket(name);
  });

  // MAGI history (IRMAA two-year lookback).
  auto* magi_box = new QGroupBox(tr("MAGI history (IRMAA lookback)"), parent);
  auto* magi_v = new QVBoxLayout(magi_box);
  magi_list_ = new QListWidget(magi_box);
  magi_list_->setObjectName(QStringLiteral("magi_history_list"));
  magi_list_->setMaximumHeight(90);
  magi_list_->setToolTip(
      tr("Prior tax-year MAGI entries used for Medicare IRMAA's two-year lookback (e.g. 2024 and 2025 for a 2026 start year). Select a year to edit or remove it."));
  magi_v->addWidget(magi_list_);
  auto* magi_form = new QFormLayout();
  magi_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  magi_year_ = new QLineEdit(magi_box);
  magi_year_->setPlaceholderText(tr("e.g. 2024"));
  magi_year_->setToolTip(tr("Four-digit prior tax year for the IRMAA two-year lookback (e.g. 2024)."));
  magi_amount_ = new QLineEdit(magi_box);
  magi_amount_->setPlaceholderText(tr("e.g. 140000"));
  magi_amount_->setToolTip(tr("Modified Adjusted Gross Income (AGI plus tax-exempt interest) in dollars for that prior tax year."));
  magi_filing_ = new QComboBox(magi_box);
  magi_filing_->setToolTip(tr("Federal filing status on that prior year's tax return (used to select the IRMAA tier table)."));
  for (const QString& c : {QStringLiteral("mfj"), QStringLiteral("single"), QStringLiteral("mfs"),
                           QStringLiteral("hoh"), QStringLiteral("qss")}) {
    magi_filing_->addItem(choice_label(c), c);
  }
  magi_lived_ = new QComboBox(magi_box);
  magi_lived_->setObjectName(QStringLiteral("magi_lived_with_spouse"));
  magi_filing_->setObjectName(QStringLiteral("magi_filing_status"));
  magi_lived_->setAttribute(Qt::WA_AlwaysShowToolTips, true);
  magi_lived_->setToolTip(tr("Lived with spouse only applies to Married Filing Separately: for that prior year, whether you lived "
         "with your spouse at any time during the year (affects IRMAA tiers). It is enabled only when that year's "
         "Filing status is Married filing separately. Leave it (not set) for other filing statuses; choosing another "
         "clears it automatically."));
  magi_lived_->addItem(tr("(not set)"), QString());
  magi_lived_->addItem(choice_label(QStringLiteral("true")), QStringLiteral("true"));
  magi_lived_->addItem(choice_label(QStringLiteral("false")), QStringLiteral("false"));
  magi_form->addRow(tr("Year"), magi_year_);
  magi_form->addRow(tr("MAGI"), magi_amount_);
  magi_form->addRow(tr("Filing status"), magi_filing_);
  magi_form->addRow(tr("Lived with spouse (MFS only)"), magi_lived_);
  if (auto* magi_lived_label = qobject_cast<QLabel*>(magi_form->labelForField(magi_lived_))) {
    magi_lived_label->setToolTip(magi_lived_->toolTip());
  }
  connect(magi_filing_, &QComboBox::currentIndexChanged, this, [this](int) {
    if (!magi_lived_ || !magi_filing_) return;
    const bool mfs = magi_filing_->currentData().toString() == QLatin1String("mfs");
    // Leaving mfs clears the flag so it is never saved on another status.
    if (!mfs && !filling_) magi_lived_->setCurrentIndex(0);
    magi_lived_->setEnabled(mfs);
  });
  update_lived_with_spouse_controls();
  magi_v->addLayout(magi_form);
  auto* magi_btns = new QHBoxLayout();
  auto* magi_save = new QPushButton(tr("Add / Update year"), magi_box);
  magi_save->setToolTip(tr("Add or update the MAGI history entry for the four-digit Year entered above."));
  magi_remove_ = new QPushButton(tr("Remove year"), magi_box);
  magi_remove_->setToolTip(tr("Remove the selected MAGI history year from the plan."));
  magi_btns->addWidget(magi_save);
  magi_btns->addWidget(magi_remove_);
  magi_btns->addStretch(1);
  magi_v->addLayout(magi_btns);
  layout->addWidget(magi_box);

  connect(magi_list_, &QListWidget::currentRowChanged, this, [this](int row) {
    if (filling_ || !text_ || row < 0) return;
    QListWidgetItem* item = magi_list_->item(row);
    if (!item) return;
    const int y = item->data(Qt::UserRole).toInt();
    const json* m = text_->find({std::string("magi_history"), std::to_string(y)});
    if (!m || !m->is_object()) return;
    magi_year_->setText(QString::number(y));
    const std::string magi_str = m->contains("magi") && (*m)["magi"].is_string()
                                     ? (*m)["magi"].get<std::string>()
                                     : (m->contains("magi") ? (*m)["magi"].dump() : std::string());
    magi_amount_->setText(QString::fromStdString(magi_str));
    const QString fs = QString::fromStdString(m->value("filing_status", std::string("mfj")));
    const int fi = magi_filing_->findData(fs);
    if (fi >= 0) magi_filing_->setCurrentIndex(fi);
    if (fs == QLatin1String("mfs") && m->contains("lived_with_spouse") &&
        (*m)["lived_with_spouse"].is_boolean()) {
      magi_lived_->setCurrentIndex((*m)["lived_with_spouse"].get<bool>() ? 1 : 2);
    } else {
      magi_lived_->setCurrentIndex(0);
    }
    magi_lived_->setEnabled(fs == QLatin1String("mfs"));
  });
  connect(magi_save, &QPushButton::clicked, this, [this] {
    bool ok = false;
    const int y = magi_year_->text().trimmed().toInt(&ok);
    if (!ok || y < 1900 || y > 2200) {
      show_message(tr("MAGI history year: a four-digit year like 2024."), true);
      return;
    }
    std::optional<bool> lived;
    if (magi_filing_->currentData().toString() == QLatin1String("mfs")) {
      if (magi_lived_->currentIndex() == 1) lived = true;
      if (magi_lived_->currentIndex() == 2) lived = false;
    }
    set_magi_history(y, magi_amount_->text(), magi_filing_->currentData().toString(), lived);
  });
  connect(magi_remove_, &QPushButton::clicked, this, [this] {
    QListWidgetItem* item = magi_list_->currentItem();
    int y = 0;
    if (item) {
      y = item->data(Qt::UserRole).toInt();
    } else {
      bool ok = false;
      y = magi_year_->text().trimmed().toInt(&ok);
      if (!ok) return;
    }
    remove_magi_history(y);
  });

  // Form SSA-44 override years.
  auto* ssa_box = new QGroupBox(tr("Form SSA-44 override years"), parent);
  auto* ssa_v = new QVBoxLayout(ssa_box);
  auto* ssa_intro = new QLabel(
      tr("Plan years in which a life-changing event (work stoppage or reduction, death of a spouse, and others) lets "
         "IRMAA use that year's own MAGI instead of the MAGI from two years back."),
      ssa_box);
  ssa_intro->setWordWrap(true);
  ssa_intro->setEnabled(false);
  ssa_v->addWidget(ssa_intro);
  ssa44_list_ = new QListWidget(ssa_box);
  ssa44_list_->setObjectName(QStringLiteral("ssa44_list"));
  ssa44_list_->setToolTip(
      tr("Calendar years where Form SSA-44 life-changing event relief is claimed, so Medicare IRMAA uses that year's MAGI instead of the two-year lookback."));
  ssa44_list_->setMaximumHeight(70);
  ssa_v->addWidget(ssa44_list_);
  auto* ssa_row = new QHBoxLayout();
  ssa44_year_ = new QLineEdit(ssa_box);
  ssa44_year_->setObjectName(QStringLiteral("ssa44_year"));
  ssa44_year_->setPlaceholderText(tr("year, e.g. 2028"));
  ssa44_year_->setToolTip(tr("Four-digit calendar year in which to apply Form SSA-44 IRMAA lookback override (e.g. retirement year)."));
  ssa44_add_ = new QPushButton(tr("Add year"), ssa_box);
  ssa44_add_->setObjectName(QStringLiteral("ssa44_add"));
  ssa44_add_->setToolTip(tr("Add the four-digit year entered on the left as a Form SSA-44 IRMAA override year."));
  ssa44_remove_ = new QPushButton(tr("Remove year"), ssa_box);
  ssa44_remove_->setObjectName(QStringLiteral("ssa44_remove"));
  ssa44_remove_->setToolTip(tr("Remove the selected Form SSA-44 override year from the plan."));
  ssa_row->addWidget(ssa44_year_, 1);
  ssa_row->addWidget(ssa44_add_);
  ssa_row->addWidget(ssa44_remove_);
  ssa_v->addLayout(ssa_row);
  layout->addWidget(ssa_box);

  const auto add_ssa_year = [this] {
    const QString t = ssa44_year_->text().trimmed();
    static const QRegularExpression year_re(QStringLiteral("^\\d{4}$"));
    bool ok = false;
    const int y = t.toInt(&ok);
    if (!ok || !year_re.match(t).hasMatch() || y < 1900 || y > 2200) {
      show_message(tr("Form SSA-44 override year: a four-digit year like 2028."), true);
      return;
    }
    if (add_ssa44_override_year(y)) ssa44_year_->clear();
  };
  connect(ssa44_add_, &QPushButton::clicked, this, add_ssa_year);
  connect(ssa44_year_, &QLineEdit::returnPressed, this, add_ssa_year);
  connect(ssa44_remove_, &QPushButton::clicked, this, [this] {
    QListWidgetItem* item = ssa44_list_->currentItem();
    if (item) {
      remove_ssa44_override_year(item->data(Qt::UserRole).toInt());
      return;
    }
    bool ok = false;
    const int y = ssa44_year_->text().trimmed().toInt(&ok);
    if (ok && remove_ssa44_override_year(y)) ssa44_year_->clear();
  });

  auto* note = new QLabel(
      tr("Click Apply to save changes and update the results while keeping this dialog open, OK to save and close, "
         "or Cancel to discard unapplied edits. Leave an optional field empty to remove it. Rates are percentages. "
         "Variants patch the base plan, so base changes reach them unless overridden."),
      parent);
  note->setWordWrap(true);
  note->setEnabled(false);
  layout->addWidget(note);
  layout->addStretch(1);
}

void PlanEditor::build_people_tab(QVBoxLayout* layout) {
  QWidget* parent = layout->parentWidget();
  for (int i = 0; i < people_; ++i) {
    const QString name = QString::fromStdString(
        text_->value()["people"][static_cast<std::size_t>(i)].value("name", std::string()));
    QFormLayout* p = add_section(layout, parent, name.isEmpty() ? tr("Person %1").arg(i + 1) : name);
    const QString at = QStringLiteral("people/%1/").arg(i);
    add(p, parent, tr("Name"), at + QStringLiteral("name"), Kind::Text, false,
        tr("Display name for this person in reports and tables (e.g. Alex or Spouse)."));
    add(p, parent, tr("Birth date"), at + QStringLiteral("birth_date"), Kind::Date, false,
        tr("Date of birth, like 09/05/1961. Determines age for RMDs, Medicare eligibility at 65, age-59½ early-withdrawal penalty, and Social Security full retirement age."));
    add(p, parent, tr("Blind"), at + QStringLiteral("blind"), Kind::Flag, true,
        tr("Adds the additional standard deduction for blindness"),
        {QString(), QStringLiteral("true"), QStringLiteral("false")});
    add(p, parent, tr("Traditional balance"), at + QStringLiteral("traditional_balance"), Kind::Money, true,
        tr("On December 31 before the first year"));
    add(p, parent, tr("Roth balance"), at + QStringLiteral("roth_balance"), Kind::Money, true,
        tr("Starting Roth IRA / Roth 401(k) balance in dollars on December 31 before First year. Qualified withdrawals are tax-free and do not affect IRMAA or ACA MAGI."));
    add(p, parent, tr("Traditional: stocks %"), at + QStringLiteral("traditional_stock_share"), Kind::Rate, true,
        tr("Stress test: the traditional account's share in stocks, the rest in 10-year Treasuries (empty: the stress "
           "test's own mix). A plan run uses the fixed returns instead."));
    add(p, parent, tr("Roth: stocks %"), at + QStringLiteral("roth_stock_share"), Kind::Rate, true,
        tr("Stress test: the Roth account's share in stocks, the rest in 10-year Treasuries (empty: the stress test's "
           "own mix). A plan run uses the fixed returns instead."));
    add(p, parent, tr("Social Security PIA (monthly)"), at + QStringLiteral("social_security_pia"), Kind::Money, true,
        tr("With a claiming age; or use the annual benefit and start year instead"));
    add(p, parent, tr("Claiming age"), at + QStringLiteral("social_security_claim_age"), Kind::Text, true,
        tr("62 to 70, or e.g. 66y6m"));
    add(p, parent, tr("Survivor benefit age"), at + QStringLiteral("survivor_benefit_age"), Kind::Text, true,
        tr("Age to start survivor benefits after a spouse's death (at least 60, or e.g. 66y6m); before survivor full "
           "retirement age the benefit is reduced. Empty: as early as possible. Can be before or after the claiming "
           "age: each month pays the larger benefit that has started"));
    if (people_ == 1) {
      const QString late = at + QStringLiteral("late_spouse/");
      add(p, parent, tr("Late spouse: birth date"), late + QStringLiteral("birth_date"), Kind::Date, true,
          tr("If you were widowed before the plan's first year: your spouse's record can pay you a survivor benefit"));
      add(p, parent, tr("Late spouse: death date"), late + QStringLiteral("death_date"), Kind::Date, true,
          tr("Before the plan's first year"));
      add(p, parent, tr("Late spouse: PIA (monthly)"), late + QStringLiteral("social_security_pia"), Kind::Money, true,
          tr("Their benefit at full retirement age, in first-year dollars. Social Security can tell you the amount"));
      add(p, parent, tr("Late spouse: claiming age"), late + QStringLiteral("social_security_claim_age"), Kind::Text,
          true, tr("The age they started benefits, like 62 or 66y6m. Empty: they hadn't started"));
    }
    add(p, parent, tr("Social Security a year"), at + QStringLiteral("social_security_annual"), Kind::Money, true,
        tr("In first-year dollars, instead of a PIA"));
    add(p, parent, tr("Social Security from year"), at + QStringLiteral("social_security_start_year"), Kind::Year, true,
        tr("Four-digit calendar year when the flat annual Social Security benefit begins (used with Social Security a year, instead of PIA + Claiming age). The age reached that year is taken as the claiming age for a survivor benefit."));
    add(p, parent, tr("RMD applicable age"), at + QStringLiteral("rmd_applicable_age"), Kind::Integer, true,
        tr("Required for birth year 1959 (73 or 75)"));
    add(p, parent, tr("Annual QCD"), at + QStringLiteral("qcd_annual"), Kind::Money, true,
        tr("Nominal qualified charitable distribution each year from age 70.5"));
    add(p, parent, tr("Part D drug coverage"), at + QStringLiteral("medicare_part_d"), Kind::Flag, true,
        tr("Empty: yes"), {QString(), QStringLiteral("true"), QStringLiteral("false")});
    add(p, parent, tr("Marketplace benchmark (monthly)"), at + QStringLiteral("marketplace_benchmark_premium"),
        Kind::Money, true, tr("Second-lowest-cost silver plan monthly premium in first year"));
    add(p, parent, tr("Marketplace premium (monthly)"), at + QStringLiteral("marketplace_premium"), Kind::Money, true,
        tr("Actual Marketplace plan monthly premium (empty: benchmark)"));
    add(p, parent, tr("Marketplace from"), at + QStringLiteral("marketplace_from"), Kind::Text, true,
        tr("YYYY-MM (empty: January of first year)"));
    add(p, parent, tr("Death date"), at + QStringLiteral("death_date"), Kind::Date, true,
        tr("Joint plans, one person at most"));
    add(p, parent, tr("Retirement date"), at + QStringLiteral("retirement_date"), Kind::Date, true,
        tr("The date this person stops working, like 06/30/2028. Scalar wages and workplace contributions are prorated by "
           "working months in that year and drop to 0 afterwards"));
    add(p, parent, tr("Wages"), at + QStringLiteral("wages"), Kind::Money, true,
        tr("Gross annual wages before pre-tax 401(k) deferral: a constant amount, or amounts by year"), {}, true);
    add(p, parent, tr("Traditional 401(k) contribution"), at + QStringLiteral("traditional_contribution"), Kind::Money,
        true, tr("Employee pre-tax deferral: lowers taxable wages and adds to the traditional balance"), {}, true);
    add(p, parent, tr("Roth 401(k) contribution"), at + QStringLiteral("roth_contribution"), Kind::Money, true,
        tr("Employee Roth contribution: stays in taxable wages and adds to the Roth balance"), {}, true);
    add(p, parent, tr("Employer match"), at + QStringLiteral("employer_match"), Kind::Money, true,
        tr("Employer contribution to the traditional balance"), {}, true);
    add(p, parent, tr("Defer Medicare until retirement"), at + QStringLiteral("defer_medicare_until_retirement"),
        Kind::Flag, true,
        tr("For creditable employer coverage past 65: Medicare starts the first month retired. Needs a retirement "
           "date; not with a Medicare start year"),
        {QString(), QStringLiteral("true"), QStringLiteral("false")});
    add(p, parent, tr("Medicare start year"), at + QStringLiteral("medicare_start_year"), Kind::Year, true,
        tr("Optional: the year Medicare starts, when deferred past 65. Not before the usual month at 65"));
    add(p, parent, tr("Medicare start month"), at + QStringLiteral("medicare_start_month"), Kind::Integer, true,
        tr("1-12, with a Medicare start year (empty: January)"));
    add(p, parent, tr("Rule of 55 balance"), at + QStringLiteral("rule_of_55_balance"), Kind::Money, true,
        tr("Portion of Traditional balance (in dollars, default $0) held in the separating employer's 401(k)/403(b). "
           "Exempt from the 10% early-withdrawal penalty when separating from service in or after the calendar year "
           "turning 55 (IRC 72(t)(2)(A)(v); does not apply to IRAs)"));
    add(p, parent, tr("Separation year"), at + QStringLiteral("separation_year"), Kind::Year, true,
        tr("Calendar year of separation from the Rule-of-55 employer (defaults to retirement_date year when set)"));
    add(p, parent, tr("Roth contribution basis"), at + QStringLiteral("roth_contribution_basis"), Kind::Money, true,
        tr("Direct Roth contribution basis as of start of plan (in dollars, default $0). Withdrawn first tax- and "
           "penalty-free at any age under IRC 408A(d)(4); ongoing Roth contributions add to basis, while earnings "
           "withdrawn before age 59½ incur ordinary income tax plus the 10% penalty"));
    add(p, parent, tr("72(t) SEPP start year"), at + QStringLiteral("sepp/start_year"), Kind::Year, true,
        tr("First calendar year of IRC 72(t)(2)(A)(iv) Substantially Equal Periodic Payments (SEPP). Continues until "
           "the later of 5 years or age 59½"));
    add(p, parent, tr("72(t) SEPP method"), at + QStringLiteral("sepp/method"), Kind::Choice, true,
        tr("SEPP calculation method: fixed (explicit annual amount), rmd (balance / IRS Single Life Expectancy), or "
           "fixed_amortization (initial balance amortized over IRS Single Life Expectancy per Notice 2022-6)"),
        {QString(), QStringLiteral("fixed"), QStringLiteral("rmd"), QStringLiteral("fixed_amortization")});
    add(p, parent, tr("72(t) SEPP annual amount"), at + QStringLiteral("sepp/annual_amount"), Kind::Money, true,
        tr("Fixed annual SEPP withdrawal in dollars (required when SEPP method is fixed)"));
    add(p, parent, tr("72(t) SEPP initial balance"), at + QStringLiteral("sepp/initial_balance"), Kind::Money, true,
        tr("Designated traditional balance in dollars for rmd or fixed_amortization SEPP (default: full Traditional balance)"));
    add(p, parent, tr("72(t) SEPP interest rate %"), at + QStringLiteral("sepp/interest_rate"), Kind::Rate, true,
        tr("Annual interest rate % for fixed_amortization SEPP (default 5% floor per IRS Notice 2022-6)"));
  }
  layout->addStretch(1);
}

void PlanEditor::build_income_tab(QVBoxLayout* layout) {
  QWidget* parent = layout->parentWidget();

  auto* intro = new QLabel(
      tr("Recurring annual income received every plan year (nominal dollars). Social Security, IRA withdrawals, "
         "QCDs, Roth conversions, and brokerage dividends are calculated by the plan automatically."),
      parent);
  intro->setWordWrap(true);
  intro->setEnabled(false);
  layout->addWidget(intro);

  QFormLayout* pension = add_section(layout, parent, tr("Pensions and annuities"));
  add(pension, parent, tr("Pensions / annuities"), QStringLiteral("recurring_income/pensions_annuities"), Kind::Money,
      true, tr("Annual nominal pension or annuity income received every plan year"), {}, true);

  QFormLayout* ordinary = add_section(layout, parent, tr("Wages and other ordinary income"));
  add(ordinary, parent, tr("Wages"), QStringLiteral("recurring_income/wages"), Kind::Money, true,
      tr("Annual wages or salary"), {}, true);
  add(ordinary, parent, tr("Other ordinary income"), QStringLiteral("recurring_income/other_ordinary_income"),
      Kind::Money, true, tr("Annual taxable ordinary income in dollars not covered elsewhere (e.g. rental net income, royalties, or alimony)."), {}, true);
  add(ordinary, parent, tr("Adjustments to income"), QStringLiteral("recurring_income/adjustments"), Kind::Money, true,
      tr("Above-the-line deductions reducing AGI"), {}, true);

  QFormLayout* interest = add_section(layout, parent, tr("Interest"));
  add(interest, parent, tr("Taxable interest"), QStringLiteral("recurring_income/taxable_interest"), Kind::Money, true,
      tr("Beyond the cash account's own interest"), {}, true);
  add(interest, parent, tr("U.S. government interest"), QStringLiteral("recurring_income/us_government_interest"),
      Kind::Money, true, tr("Taxable federally, exempt from Wisconsin income tax"), {}, true);
  add(interest, parent, tr("Tax-exempt interest"), QStringLiteral("recurring_income/tax_exempt_interest"), Kind::Money,
      true, tr("Federally exempt municipal bond interest (counts in IRMAA MAGI and SS provisional income)"), {}, true);
  add(interest, parent, tr("WI-exempt municipal interest"),
      QStringLiteral("recurring_income/tax_exempt_interest_wi_exempt"), Kind::Money, true,
      tr("Subset of tax-exempt interest also exempt in Wisconsin"), {}, true);

  QFormLayout* inv = add_section(layout, parent, tr("Dividends and capital gains"));
  add(inv, parent, tr("Ordinary dividends"), QStringLiteral("recurring_income/ordinary_dividends"), Kind::Money, true,
      tr("Total recurring ordinary dividends (beyond the brokerage account)"), {}, true);
  add(inv, parent, tr("Qualified dividends"), QStringLiteral("recurring_income/qualified_dividends"), Kind::Money, true,
      tr("Portion of ordinary dividends taxed at capital-gains rates"), {}, true);
  add(inv, parent, tr("Long-term capital gains"), QStringLiteral("recurring_income/long_term_capital_gains"),
      Kind::Money, true, tr("Annual realized long-term capital gains in dollars outside the modeled brokerage account (taxed at preferential LTCG rates)."), {}, true);
  add(inv, parent, tr("Short-term capital gains"), QStringLiteral("recurring_income/short_term_capital_gains"),
      Kind::Money, true, tr("Annual realized short-term capital gains in dollars outside the modeled brokerage account (taxed at ordinary income rates)."), {}, true);

  layout->addStretch(1);
}

void PlanEditor::build_brokerage_tab(QVBoxLayout* layout) {
  QWidget* parent = layout->parentWidget();

  auto* intro = new QLabel(
      tr("Taxable brokerage account held jointly in a joint plan. Requires Spending to be set (use 0 for none). "
         "Dividends are paid out in cash each year; sales realize long-term gains or losses in proportion to average "
         "cost basis."),
      parent);
  intro->setWordWrap(true);
  intro->setEnabled(false);
  layout->addWidget(intro);

  QFormLayout* br = add_section(layout, parent, tr("Brokerage account"));
  add(br, parent, tr("Market value"), QStringLiteral("brokerage/balance"), Kind::Money, true,
      tr("Market value on December 31 before the first year"));
  add(br, parent, tr("Cost basis"), QStringLiteral("brokerage/basis"), Kind::Money, true,
      tr("Total cost basis on December 31 before the first year"));
  add(br, parent, tr("Dividend yield %"), QStringLiteral("brokerage/dividend_yield"), Kind::Rate, true,
      tr("Annual dividend yield paid out in cash"));
  add(br, parent, tr("Qualified dividend share %"), QStringLiteral("brokerage/qualified_share"), Kind::Rate, true,
      tr("Share of dividends that are qualified (empty: 100%)"));
  add(br, parent, tr("Price return %"), QStringLiteral("brokerage/price_return"), Kind::Rate, true,
      tr("Annual growth of holdings, dividends aside"));
  add(br, parent, tr("Stocks %"), QStringLiteral("brokerage/stock_share"), Kind::Rate, true,
      tr("Stress test: the account's share in stocks, the rest in 10-year Treasuries (empty: the stress test's own "
         "mix). The dividend yield stays as given; the price return makes up the rest of the mix's return."));
  add(br, parent, tr("Step-up at death"), QStringLiteral("brokerage/step_up_at_death"), Kind::Choice, true,
      tr("Required in a joint plan with a death date: half (joint tenancy), full (community/Wisconsin marital "
         "property), or none"),
      {QString(), QStringLiteral("half"), QStringLiteral("full"), QStringLiteral("none")});
  add(br, parent, tr("Lot method"), QStringLiteral("brokerage/lot_method"), Kind::Choice, true,
      tr("Which lots a sale takes: average cost (empty: the default; every gain long-term), fifo (oldest "
         "first) or hifo (highest cost for the value first, usually the least tax). Tax lots (acquired year, "
         "value and basis each) are listed in the file as brokerage.lots; with them, Market value and Cost "
         "basis are their totals."),
      {QString(), QStringLiteral("average"), QStringLiteral("fifo"), QStringLiteral("hifo")});
  add(br, parent, tr("Harvest losses at %"), QStringLiteral("brokerage/harvest_losses"), Kind::Rate, true,
      tr("Tax-loss harvesting at each year-end: a lot down by at least this share of its cost (0: any loss) is "
         "sold and the money put in a similar fund that isn't substantially identical, so the wash sale rule "
         "(IRC 1091) doesn't disallow the loss. Empty: no loss harvesting."));
  add(br, parent, tr("Harvest gains in the 0% bracket"), QStringLiteral("brokerage/harvest_gains"), Kind::Flag, true,
      tr("Tax-gain harvesting at each year-end: long-term gains are realized and bought back at once, raising "
         "the basis, as far as taxable income stays in the 0% long-term capital gain bracket and under any "
         "conversion IRMAA or ACA cap. It can raise state tax, Social Security taxation, IRMAA and ACA premiums."),
      {QString(), QStringLiteral("true"), QStringLiteral("false")});
  // A row for each of the plan's first years (brokerage.planned_sales);
  // later years are edited in the file.
  constexpr int kPlannedSaleRows = 5;
  for (int nth = 1; nth <= kPlannedSaleRows; ++nth) {
    add(br, parent, tr("Planned sale, year %1").arg(nth), QStringLiteral("brokerage/planned_sales/year%1").arg(nth),
        Kind::Money, true,
        tr("At least this much of the brokerage account is sold that year, such as a large position sold at "
           "once or over several years; spending can sell more, and what it doesn't need goes to cash. The "
           "rows follow the first year; sales after the fifth year are edited in the file."));
    fields_.back().plan_year = nth;
  }

  auto* btn_row = new QHBoxLayout();
  brokerage_remove_ = new QPushButton(tr("Remove brokerage account"), parent);
  brokerage_remove_->setObjectName(QStringLiteral("brokerage_remove"));
  brokerage_remove_->setToolTip(tr("Remove the entire taxable brokerage account section from the plan."));
  btn_row->addWidget(brokerage_remove_);
  btn_row->addStretch(1);
  layout->addLayout(btn_row);
  connect(brokerage_remove_, &QPushButton::clicked, this, [this] { remove_brokerage(); });

  layout->addStretch(1);
}

void PlanEditor::build_variants_tab(QVBoxLayout* layout) {
  QWidget* parent = layout->parentWidget();

  auto* intro = new QLabel(
      tr("Each variant is a copy of the base plan with some things changed, so you can compare strategies side by side."),
      parent);
  intro->setWordWrap(true);
  intro->setEnabled(false);
  layout->addWidget(intro);

  variant_list_ = new QListWidget(parent);
  variant_list_->setObjectName(QStringLiteral("variant_list"));
  variant_list_->setMaximumHeight(120);
  variant_list_->setToolTip(tr("Scenario variants defined in this plan. Select a variant to edit what it changes."));
  layout->addWidget(variant_list_);

  auto* btns = new QHBoxLayout();
  variant_add_ = new QPushButton(tr("Add"), parent);
  variant_add_->setObjectName(QStringLiteral("variant_add"));
  variant_add_->setToolTip(tr("Add a new empty scenario variant that starts identical to the base plan."));
  variant_dup_ = new QPushButton(tr("Duplicate"), parent);
  variant_dup_->setObjectName(QStringLiteral("variant_duplicate"));
  variant_dup_->setToolTip(tr("Create a copy of the currently selected scenario variant."));
  variant_remove_ = new QPushButton(tr("Remove"), parent);
  variant_remove_->setObjectName(QStringLiteral("variant_remove"));
  variant_remove_->setToolTip(tr("Delete the currently selected scenario variant from the plan."));
  btns->addWidget(variant_add_);
  btns->addWidget(variant_dup_);
  btns->addWidget(variant_remove_);
  variant_base_ = new QPushButton(tr("Make this the base plan"), parent);
  variant_base_->setObjectName(QStringLiteral("variant_make_base"));
  variant_base_->setToolTip(tr("Swap this variant with the base plan. The base becomes a variant, and every plan's "
                               "results stay the same."));
  btns->addWidget(variant_base_);
  btns->addStretch(1);
  layout->addLayout(btns);

  variant_box_ = new QGroupBox(tr("Selected variant"), parent);
  auto* vbox = new QVBoxLayout(variant_box_);
  auto* form = new QFormLayout();
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);

  variant_name_ = new QLineEdit(variant_box_);
  variant_name_->setObjectName(QStringLiteral("variant_name"));
  variant_name_->setToolTip(tr("Display name of this scenario variant in the plan selector, charts, and Compare table."));
  form->addRow(tr("Variant name"), variant_name_);
  variant_note_ = new QLineEdit(variant_box_);
  variant_note_->setObjectName(QStringLiteral("variant_note"));
  variant_note_->setPlaceholderText(tr("not set"));
  variant_note_->setToolTip(tr("Your own note about this variant, shown on the Summary"));
  form->addRow(tr("Notes"), variant_note_);

  add_variant_field(form, variant_box_, tr("Spending"), QStringLiteral("spending"), Kind::Money,
                    tr("Override base spending (empty: inherit from base)"));
  add_variant_field(form, variant_box_, tr("Investment return %"), QStringLiteral("investment_return"), Kind::Rate,
                    tr("Override base investment return"));
  add_variant_field(form, variant_box_, tr("Withdrawal order"), QStringLiteral("withdrawal_order"), Kind::Choice,
                    tr("Override withdrawal order"),
                    {QString(), QStringLiteral("brokerage_first"), QStringLiteral("traditional_first")});
  add_variant_field(form, variant_box_, tr("Conversion strategy"), QStringLiteral("conversions/strategy"), Kind::Choice,
                    tr("Override Roth conversion strategy"),
                    {QString(), QStringLiteral("none"), QStringLiteral("fill_bracket"), QStringLiteral("fixed")});
  add_variant_field(form, variant_box_, tr("Fill up to bracket %"), QStringLiteral("conversions/fill_rate"), Kind::Rate,
                    tr("Override bracket fill rate"));
  add_variant_field(form, variant_box_, tr("Stay within IRMAA tier"), QStringLiteral("conversions/max_irmaa_tier"),
                    Kind::Integer, tr("0 is no surcharge"));
  add_variant_field(form, variant_box_, tr("Max ACA % of poverty line"),
                    QStringLiteral("conversions/max_aca_income_percent"), Kind::Integer, tr("e.g. 400"));
  add_variant_field(form, variant_box_, tr("Conversions from year"), QStringLiteral("conversions/first_year"),
                    Kind::Year, tr("Override the first four-digit calendar year for Roth conversions in this variant (empty: inherit from base)."));
  add_variant_field(form, variant_box_, tr("Conversions through year"), QStringLiteral("conversions/last_year"),
                    Kind::Year, tr("Override the last four-digit calendar year for Roth conversions in this variant (empty: inherit from base)."));
  add_variant_field(form, variant_box_, tr("Withdrawal max bracket %"),
                    QStringLiteral("withdrawal_limits/max_bracket_rate"), Kind::Rate,
                    tr("Override the maximum federal tax bracket percentage for taxable withdrawals before tapping Roth (empty: inherit from base)."));
  add_variant_field(form, variant_box_, tr("Withdrawal max IRMAA tier"),
                    QStringLiteral("withdrawal_limits/max_irmaa_tier"), Kind::Integer,
                    tr("Override the maximum Medicare IRMAA tier (0 = no surcharge) for taxable withdrawals before tapping Roth (empty: inherit from base)."));
  add_variant_field(form, variant_box_, tr("Withdrawal max ACA %"),
                    QStringLiteral("withdrawal_limits/max_aca_income_percent"), Kind::Integer,
                    tr("Override the maximum ACA income percentage of the federal poverty line (e.g. 400) before tapping Roth (empty: inherit from base)."));
  add_variant_field(form, variant_box_, tr("Pensions / annuities"),
                    QStringLiteral("recurring_income/pensions_annuities"), Kind::Money,
                    tr("Override annual pension/annuity income in dollars for this variant (empty: inherit from base)."), {}, true);
  add_variant_field(form, variant_box_, tr("Tax rate on trad. left %"), QStringLiteral("ending_traditional_tax_rate"),
                    Kind::Rate, tr("Override the assumed tax rate percentage on remaining Traditional balances for after-tax ending value (empty: inherit from base)."));
  vbox->addLayout(form);

  auto* patch_label = new QLabel(tr("Advanced: every change as JSON, for fields not listed above"), variant_box_);
  vbox->addWidget(patch_label);
  variant_patch_ = new QPlainTextEdit(variant_box_);
  variant_patch_->setObjectName(QStringLiteral("variant_patch"));
  variant_patch_->setMaximumHeight(110);
  variant_patch_->setToolTip(
      tr("What this variant changes, as a JSON merge patch (RFC 7386) over the base plan. It can change any plan field."));
  vbox->addWidget(variant_patch_);

  auto* patch_btns = new QHBoxLayout();
  variant_patch_apply_ = new QPushButton(tr("Apply patch JSON"), variant_box_);
  variant_patch_apply_->setToolTip(tr("Validate and stage the JSON merge patch edited above onto the selected variant."));
  variant_patch_revert_ = new QPushButton(tr("Revert patch"), variant_box_);
  variant_patch_revert_->setToolTip(tr("Discard unsaved edits in the Patch JSON box and restore the variant's current patch."));
  patch_btns->addWidget(variant_patch_apply_);
  patch_btns->addWidget(variant_patch_revert_);
  patch_btns->addStretch(1);
  vbox->addLayout(patch_btns);

  layout->addWidget(variant_box_);
  layout->addStretch(1);

  connect(variant_list_, &QListWidget::currentRowChanged, this, [this](int) {
    if (!filling_) fill_selected_variant();
  });
  connect(variant_add_, &QPushButton::clicked, this, [this] {
    add_variant(tr("Variant %1").arg(variant_count() + 1), json::object());
  });
  connect(variant_dup_, &QPushButton::clicked, this, [this] {
    const int idx = selected_variant();
    if (idx >= 0) duplicate_variant(idx);
  });
  connect(variant_remove_, &QPushButton::clicked, this, [this] {
    const int idx = selected_variant();
    if (idx >= 0) remove_variant(idx);
  });
  connect(variant_name_, &QLineEdit::editingFinished, this, [this] {
    if (filling_) return;
    const int idx = selected_variant();
    if (idx >= 0) rename_variant(idx, variant_name_->text());
  });
  connect(variant_base_, &QPushButton::clicked, this, [this] { make_variant_base(selected_variant()); });
  connect(variant_note_, &QLineEdit::editingFinished, this, [this] {
    if (filling_) return;
    const int idx = selected_variant();
    if (idx >= 0) set_variant_note(idx, variant_note_->text());
  });
  connect(variant_note_, &QLineEdit::textEdited, this, [this] {
    if (!filling_) update_dirty();
  });
  connect(variant_name_, &QLineEdit::textEdited, this, [this] {
    if (!filling_) update_dirty();
  });
  connect(variant_patch_, &QPlainTextEdit::textChanged, this, [this] {
    if (!filling_) update_dirty();
  });
  connect(variant_patch_apply_, &QPushButton::clicked, this, [this] {
    const int idx = selected_variant();
    if (idx < 0 || !text_) return;
    try {
      const json parsed = json::parse(variant_patch_->toPlainText().toStdString());
      if (!parsed.is_object()) {
        show_message(tr("Variant patch must be a JSON object."), true);
        return;
      }
      set_variant_patch(idx, parsed);
    } catch (const std::exception& e) {
      show_message(tr("Patch JSON is not valid: %1").arg(QString::fromUtf8(e.what())), true);
    }
  });
  connect(variant_patch_revert_, &QPushButton::clicked, this, [this] { fill_selected_variant(); });
}

void PlanEditor::add(QFormLayout* form, QWidget* parent, const QString& label, const QString& key, Kind kind,
                     bool optional, const QString& tip, QStringList choices, bool by_year) {
  Field f;
  f.key = key;
  f.path = parse_key(key);
  f.kind = kind;
  f.optional = optional;
  f.choices = std::move(choices);
  if (kind == Kind::Choice || kind == Kind::Flag) {
    auto* combo = new QComboBox(parent);
    for (const QString& c : f.choices) combo->addItem(c.isEmpty() ? tr("(not set)") : choice_label(c), c);
    f.widget = combo;
    connect(combo, qOverload<int>(&QComboBox::activated), this, [this, i = fields_.size()] {
      if (i < fields_.size()) commit(fields_[i]);
    });
  } else {
    auto* line = new QLineEdit(parent);
    if (optional) line->setPlaceholderText(tr("not set"));
    f.widget = line;
    if (kind == Kind::Date) {
      QAction* pick = line->addAction(calendar_icon(), QLineEdit::TrailingPosition);
      pick->setToolTip(tr("Pick the date from a calendar"));
      connect(pick, &QAction::triggered, this, [this, line, i = fields_.size()] { pick_date(line, i); });
    }
    connect(line, &QLineEdit::editingFinished, this, [this, i = fields_.size()] {
      if (i < fields_.size()) commit(fields_[i]);
    });
    connect(line, &QLineEdit::textEdited, this, [this] {
      if (!filling_) update_dirty();
    });
  }
  f.widget->setObjectName(key);
  if (!tip.isEmpty()) f.widget->setToolTip(tip);
  QWidget* row = f.widget;
  if (by_year && kind == Kind::Money) {
    add_by_year_button(form, parent, label, f.widget, key, false);
    row = f.widget->parentWidget();
  } else {
    form->addRow(label, f.widget);
  }
  f.row = row;
  f.label = qobject_cast<QLabel*>(form->labelForField(row));
  f.label_text = label;
  if (const auto* line = qobject_cast<QLineEdit*>(f.widget)) f.placeholder = line->placeholderText();
  fields_.push_back(std::move(f));
}

void PlanEditor::pick_date(QLineEdit* line, std::size_t index) {
  QMenu menu(line);
  auto* calendar = new QCalendarWidget(&menu);
  calendar->setObjectName(QStringLiteral("date_calendar"));
  calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
  calendar->setMinimumSize(calendar->sizeHint() + QSize(40, 50));  // room for six weeks
  if (const QDate d = typed_date(line->text()); d.isValid()) calendar->setSelectedDate(d);
  auto* holder = new QWidgetAction(&menu);
  holder->setDefaultWidget(calendar);
  menu.addAction(holder);
  std::optional<QDate> picked;
  // clicked: a day. activated: Enter on one. Changing the month is neither.
  for (const auto signal : {&QCalendarWidget::clicked, &QCalendarWidget::activated}) {
    connect(calendar, signal, &menu, [&menu, &picked](const QDate& d) {
      picked = d;
      menu.close();
    });
  }
  menu.exec(line->mapToGlobal(QPoint(0, line->height())));
  if (!picked || index >= fields_.size() || fields_[index].widget != line) return;
  line->setText(picked->toString(QStringLiteral("MM/dd/yyyy")));
  commit(fields_[index]);
}

void PlanEditor::add_variant_field(QFormLayout* form, QWidget* parent, const QString& label, const QString& patch_key,
                                   Kind kind, const QString& tip, QStringList choices, bool by_year) {
  VariantField vf;
  vf.patch_key = patch_key;
  vf.kind = kind;
  vf.choices = std::move(choices);
  if (kind == Kind::Choice || kind == Kind::Flag) {
    auto* combo = new QComboBox(parent);
    for (const QString& c : vf.choices) combo->addItem(c.isEmpty() ? tr("(same as base)") : choice_label(c), c);
    vf.widget = combo;
    connect(combo, qOverload<int>(&QComboBox::activated), this, [this, patch_key] {
      if (filling_) return;
      const int idx = selected_variant();
      const VariantField* x = variant_field(patch_key);
      if (idx < 0 || !x) return;
      auto* cb = qobject_cast<QComboBox*>(x->widget);
      const int ci = cb->currentIndex();
      const QString val = (ci >= 0 && ci < x->choices.size()) ? x->choices[ci] : QString();
      edit_variant_field(idx, patch_key, val);
    });
  } else {
    auto* line = new QLineEdit(parent);
    line->setPlaceholderText(tr("same as base"));
    vf.widget = line;
    connect(line, &QLineEdit::editingFinished, this, [this, patch_key] {
      if (filling_) return;
      const int idx = selected_variant();
      const VariantField* x = variant_field(patch_key);
      if (idx < 0 || !x) return;
      auto* le = qobject_cast<QLineEdit*>(x->widget);
      if (le->text() == shown_variant_field(idx, *x) && !held_variant_.count(patch_key)) return;
      edit_variant_field(idx, patch_key, le->text());
    });
    connect(line, &QLineEdit::textEdited, this, [this] {
      if (!filling_) update_dirty();
    });
  }
  vf.widget->setObjectName(QStringLiteral("variant_patch/") + patch_key);
  if (!tip.isEmpty()) vf.widget->setToolTip(tip);
  QWidget* row = vf.widget;
  if (by_year && kind == Kind::Money) {
    add_by_year_button(form, parent, label, vf.widget, patch_key, true);
    row = vf.widget->parentWidget();
  } else {
    form->addRow(label, vf.widget);
  }
  vf.label = qobject_cast<QLabel*>(form->labelForField(row));
  vf.label_text = label;
  if (const auto* line = qobject_cast<QLineEdit*>(vf.widget)) vf.placeholder = line->placeholderText();
  variant_fields_.push_back(std::move(vf));
}

void PlanEditor::build_more_options() {
  sections_.clear();
  for (Field& f : fields_) {
    f.rare = rare_field(f.key);
    if (!f.rare) continue;
    auto* box = qobject_cast<QGroupBox*>(f.row->parentWidget());
    if (!box) {
      f.rare = false;
      continue;
    }
    if (std::any_of(sections_.begin(), sections_.end(), [&](const Section& s) { return s.box == box; })) continue;
    auto* more = new QPushButton(box);
    more->setObjectName(QStringLiteral("more_options"));
    more->setAutoDefault(false);
    qobject_cast<QFormLayout*>(box->layout())->addRow(QString(), more);
    sections_.push_back({box, more, box->title()});
    connect(more, &QPushButton::clicked, this, [this, title = box->title()] {
      if (open_sections_.erase(title) == 0) open_sections_.insert(title);
      update_more_options();
    });
  }
}

void PlanEditor::update_more_options() {
  for (const Section& s : sections_) {
    const bool open = open_sections_.count(s.title) > 0;
    QStringList hidden;
    bool any_extra = false;
    for (Field& f : fields_) {
      if (!f.rare || f.row->parentWidget() != s.box) continue;
      bool in_use = f.needed || held_.count(f.key) > 0;
      // Asked of everyone married filing separately, though it can be left out.
      if (f.key == QLatin1String("lived_with_spouse")) {
        in_use = in_use || field_text(QStringLiteral("filing_status")) == QLatin1String("mfs");
      }
      if (const auto* combo = qobject_cast<QComboBox*>(f.widget)) {
        in_use = in_use || !combo->currentData().toString().isEmpty();
      } else if (const auto* line = qobject_cast<QLineEdit*>(f.widget)) {
        in_use = in_use || (line->isEnabled() && !line->text().isEmpty());
      }
      f.seen = f.seen || in_use;
      if (!f.seen) {
        any_extra = true;
        if (!open) hidden << f.label_text;
      }
      f.row->setVisible(open || f.seen);
      if (f.label) f.label->setVisible(open || f.seen);
    }
    s.more->setVisible(any_extra);
    s.more->setText(open ? tr("Fewer options") : tr("More options (%1)").arg(hidden.size()));
    s.more->setToolTip(open ? tr("Hide the fields this plan doesn't use.")
                            : tr("Fields few plans use: %1").arg(hidden.join(QStringLiteral(", "))));
  }
}

QString PlanEditor::shown(const Field& f) const {
  const json* v = text_ ? text_->find(f.path) : nullptr;
  if (!v || v->is_null()) return {};
  const QString raw =
      v->is_string() ? QString::fromStdString(v->get<std::string>()) : QString::fromStdString(v->dump());
  return f.kind == Kind::Rate ? rate_to_percent(raw) : friendly_value(f.kind, raw);
}

QString PlanEditor::shown_variant_field(int index, const VariantField& vf) const {
  if (!text_ || index < 0 || index >= variant_count()) return {};
  const json* v = text_->find(variant_patch_path(index, vf.patch_key));
  if (!v || v->is_null()) return {};
  if (v->is_object()) return tr("by year (in the file)");  // amounts by year: edited in the file
  const QString raw =
      v->is_string() ? QString::fromStdString(v->get<std::string>()) : QString::fromStdString(v->dump());
  return vf.kind == Kind::Rate ? rate_to_percent(raw) : friendly_value(vf.kind, raw);
}

namespace {
const JsonPath kFederalCarryover{std::string("deductions"), std::string("charitable_carryover")};
const JsonPath kWisconsinCarryover{std::string("deductions"), std::string("wi_charitable_carryover")};
}  // namespace

void PlanEditor::place_carryover(Field& f) {
  const json* start = text_ ? text_->find(JsonPath{std::string("start_year")}) : nullptr;
  const bool known = start && start->is_number_integer();
  const int year = known ? start->get<int>() - f.years_before_start : 0;
  const std::string object = f.wisconsin ? "wi_charitable_carryover" : "charitable_carryover";
  f.path = JsonPath{std::string("deductions"), object, known ? std::to_string(year) : std::string()};
  f.key = QStringLiteral("deductions/%1/").arg(QString::fromStdString(object)) +
          (known ? QString::number(year) : QStringLiteral("back%1").arg(f.years_before_start));
  f.widget->setObjectName(f.key);
  bool enabled = known;
  if (f.wisconsin) {
    const json* state = text_->find(JsonPath{std::string("state")});
    enabled = enabled && state && state->is_string() && state->get<std::string>() == "us-wi";
    // Not in the file: the federal carryover is Wisconsin's, shown greyed.
    if (auto* line = qobject_cast<QLineEdit*>(f.widget)) {
      const json* federal = known && !text_->find(kWisconsinCarryover)
                                ? text_->find(JsonPath{std::string("deductions"), std::string("charitable_carryover"),
                                                       std::to_string(year)})
                                : nullptr;
      line->setPlaceholderText(federal && federal->is_string()
                                   ? tr("federal: %1").arg(QString::fromStdString(federal->get<std::string>()))
                                   : tr("not set"));
    }
  }
  f.widget->setEnabled(enabled);
  if (auto* form = qobject_cast<QFormLayout*>(f.widget->parentWidget()->layout())) {
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(f.widget))) {
      const QString prefix = f.wisconsin ? tr("WI carryover") : tr("Carryover");
      label->setText(known ? tr("%1 from %2").arg(prefix).arg(year)
                           : tr("%1, %2 years back").arg(prefix).arg(f.years_before_start));
    }
  }
}

void PlanEditor::place_planned_sale(Field& f) {
  const json* start = text_ ? text_->find(JsonPath{std::string("start_year")}) : nullptr;
  const bool known = start && start->is_number_integer();
  const int year = known ? start->get<int>() + f.plan_year - 1 : 0;
  f.path = JsonPath{std::string("brokerage"), std::string("planned_sales"),
                    known ? std::to_string(year) : std::string()};
  f.key = QStringLiteral("brokerage/planned_sales/") +
          (known ? QString::number(year) : QStringLiteral("year%1").arg(f.plan_year));
  f.widget->setObjectName(f.key);
  f.widget->setEnabled(known);
  if (auto* form = qobject_cast<QFormLayout*>(f.widget->parentWidget()->layout())) {
    if (auto* label = qobject_cast<QLabel*>(form->labelForField(f.widget))) {
      label->setText(known ? tr("Planned sale %1").arg(year) : tr("Planned sale, year %1").arg(f.plan_year));
    }
  }
}

void PlanEditor::update_lived_with_spouse_controls() {
  // Plan tab: enable Lived with spouse only while Filing status is mfs.
  QComboBox* status = nullptr;
  QComboBox* lived = nullptr;
  for (const Field& f : fields_) {
    if (f.key == QLatin1String("filing_status")) status = qobject_cast<QComboBox*>(f.widget);
    if (f.key == QLatin1String("lived_with_spouse")) lived = qobject_cast<QComboBox*>(f.widget);
  }
  if (status && lived) {
    const bool mfs = status->currentData().toString() == QLatin1String("mfs");
    lived->setEnabled(mfs);
    if (lived_label_) lived_label_->setEnabled(mfs);
  }
  // MAGI history row editor: same rule for the selected prior year's status.
  if (magi_filing_ && magi_lived_) {
    magi_lived_->setEnabled(magi_filing_->currentData().toString() == QLatin1String("mfs"));
  }
}

void PlanEditor::fill() {
  filling_ = true;
  for (auto& f : fields_) {
    if (f.years_before_start > 0) place_carryover(f);
    if (f.plan_year > 0) place_planned_sale(f);
    const auto held = held_.find(f.key);
    const QString t = held != held_.end() ? held->second : shown(f);
    if (auto* combo = qobject_cast<QComboBox*>(f.widget)) {
      int i = static_cast<int>(f.choices.indexOf(t));
      if (i < 0) {  // a value the form doesn't list: show it as it is
        f.choices << t;
        combo->addItem(choice_label(t), t);
        i = static_cast<int>(f.choices.size()) - 1;
      }
      combo->setCurrentIndex(i);
    } else if (auto* line = qobject_cast<QLineEdit*>(f.widget)) {
      // Amounts by year are an object: shown, not edited here.
      const json* v = text_ ? text_->find(f.path) : nullptr;
      const bool by_year = v && v->is_object();
      const QString shown_text = by_year ? tr("by year (in the file)") : t;
      line->setReadOnly(by_year);
      if (line->text() != shown_text) {
        line->setText(shown_text);
        line->setCursorPosition(0);  // a long note shows its start
      }
      line->setStyleSheet({});
    }
  }
  if (brokerage_remove_) {
    const bool has_br = text_ && text_->value().contains("brokerage") && text_->value()["brokerage"].is_object();
    brokerage_remove_->setEnabled(has_br);
  }
  fill_cash_buckets();
  fill_mortgages();
  fill_life_events();
  fill_magi_history();
  fill_ssa44();
  fill_variants();
  filling_ = false;
  update_lived_with_spouse_controls();
  show_needs();
  update_dirty();
}

void PlanEditor::fill_cash_buckets() {
  if (!cash_bucket_list_) return;
  const bool prev_filling = filling_;
  filling_ = true;
  cash_bucket_list_->clear();
  if (text_ && text_->value().contains("cash_buckets") && text_->value()["cash_buckets"].is_array()) {
    for (const auto& b : text_->value()["cash_buckets"]) {
      if (!b.is_object()) continue;
      const QString name = QString::fromStdString(b.value("name", std::string()));
      const QString bal = QString::fromStdString(b.contains("balance") && b["balance"].is_string()
                                                     ? b["balance"].get<std::string>()
                                                     : (b.contains("balance") ? b["balance"].dump() : std::string("0")));
      const QString rate_raw = QString::fromStdString(
          b.contains("interest_rate") && b["interest_rate"].is_string()
              ? b["interest_rate"].get<std::string>()
              : (b.contains("interest_rate") ? b["interest_rate"].dump() : std::string("0")));
      const QString rate_pct = rate_to_percent(rate_raw);
      const QString tt = QString::fromStdString(b.value("tax_treatment", std::string("ordinary")));
      const bool excl = b.value("exclude_from_withdrawals", false);
      QString label = QStringLiteral("%1: $%2 @ %3% (%4)").arg(name, bal, rate_pct.isEmpty() ? QStringLiteral("0") : rate_pct, choice_label(tt));
      if (excl) label += tr(" [ring-fenced]");
      auto* item = new QListWidgetItem(label, cash_bucket_list_);
      item->setData(Qt::UserRole, name);
    }
  }
  if (cash_bucket_remove_) cash_bucket_remove_->setEnabled(cash_bucket_list_->count() > 0);
  filling_ = prev_filling;
}

void PlanEditor::fill_magi_history() {
  if (!magi_list_) return;
  const bool prev_filling = filling_;
  filling_ = true;
  magi_list_->clear();
  if (text_ && text_->value().contains("magi_history") && text_->value()["magi_history"].is_object()) {
    std::vector<int> years;
    for (const auto& [k, v] : text_->value()["magi_history"].items()) {
      try {
        years.push_back(std::stoi(k));
      } catch (const std::exception&) {
      }
    }
    std::sort(years.begin(), years.end());
    for (int y : years) {
      const auto& v = text_->value()["magi_history"][std::to_string(y)];
      const QString magi = QString::fromStdString(v.contains("magi") && v["magi"].is_string()
                                                      ? v["magi"].get<std::string>()
                                                      : (v.contains("magi") ? v["magi"].dump() : std::string()));
      const QString fs = QString::fromStdString(v.value("filing_status", std::string()));
      auto* item = new QListWidgetItem(QStringLiteral("%1: $%2 (%3)").arg(y).arg(magi, choice_label(fs)), magi_list_);
      item->setData(Qt::UserRole, y);
    }
  }
  if (magi_remove_) magi_remove_->setEnabled(magi_list_->count() > 0);
  filling_ = prev_filling;
}

void PlanEditor::fill_variants() {
  if (!variant_list_) return;
  const bool prev_filling = filling_;
  filling_ = true;
  const int prev_row = variant_list_->currentRow();
  variant_list_->clear();
  const int n = variant_count();
  for (int i = 0; i < n; ++i) {
    const auto& v = text_->value()["variants"][static_cast<std::size_t>(i)];
    const QString name = QString::fromStdString(v.value("name", std::string()));
    const QString summary = summarize_patch(v.contains("patch") ? v["patch"] : json::object());
    variant_list_->addItem(QStringLiteral("%1 — %2").arg(name, summary));
  }
  if (n > 0) {
    const int target = (prev_row >= 0 && prev_row < n) ? prev_row : 0;
    variant_list_->setCurrentRow(target);
  }
  filling_ = prev_filling;
  fill_selected_variant();
}

void PlanEditor::fill_selected_variant() {
  if (!variant_box_) return;
  const bool prev_filling = filling_;
  filling_ = true;
  const int idx = selected_variant();
  const bool valid = text_ && idx >= 0 && idx < variant_count();
  if (idx != held_variant_index_) held_variant_.clear();
  held_variant_index_ = idx;
  variant_box_->setEnabled(valid);
  if (variant_dup_) variant_dup_->setEnabled(valid);
  if (variant_remove_) variant_remove_->setEnabled(valid);
  if (variant_base_) variant_base_->setEnabled(valid);

  if (!valid) {
    if (variant_name_) {
      variant_name_->clear();
      variant_name_->setStyleSheet({});
    }
    if (variant_note_) variant_note_->clear();
    for (auto& vf : variant_fields_) {
      if (auto* combo = qobject_cast<QComboBox*>(vf.widget)) {
        combo->setCurrentIndex(0);
      } else if (auto* line = qobject_cast<QLineEdit*>(vf.widget)) {
        line->clear();
        line->setStyleSheet({});
      }
    }
    variant_patch_saved_.clear();
    if (variant_patch_) variant_patch_->clear();
    filling_ = prev_filling;
    show_needs();
    update_dirty();
    return;
  }

  const auto& v = text_->value()["variants"][static_cast<std::size_t>(idx)];
  const QString name = QString::fromStdString(v.value("name", std::string()));
  if (variant_name_) {
    variant_name_->setText(name);
    variant_name_->setStyleSheet({});
  }
  if (variant_note_) variant_note_->setText(QString::fromStdString(v.value("description", std::string())));
  for (auto& vf : variant_fields_) {
    const auto held = held_variant_.find(vf.patch_key);
    const QString t = held != held_variant_.end() ? held->second : shown_variant_field(idx, vf);
    if (auto* combo = qobject_cast<QComboBox*>(vf.widget)) {
      int ci = static_cast<int>(vf.choices.indexOf(t));
      if (ci < 0) {
        vf.choices << t;
        combo->addItem(choice_label(t), t);
        ci = static_cast<int>(vf.choices.size()) - 1;
      }
      combo->setCurrentIndex(ci);
    } else if (auto* line = qobject_cast<QLineEdit*>(vf.widget)) {
      // Amounts by year are an object: shown, not edited here.
      const json* cur = text_->find(variant_patch_path(idx, vf.patch_key));
      const bool by_year = cur && cur->is_object();
      line->setReadOnly(by_year);
      line->setText(by_year ? tr("by year (in the file)") : t);
      line->setStyleSheet({});
    }
  }
  const json patch = v.contains("patch") ? v["patch"] : json::object();
  variant_patch_saved_ = QString::fromStdString(patch.dump(2));
  if (variant_patch_) variant_patch_->setPlainText(variant_patch_saved_);
  filling_ = prev_filling;
  show_needs();
  update_dirty();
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

PlanEditor::VariantField* PlanEditor::variant_field(const QString& patch_key) {
  for (auto& vf : variant_fields_) {
    if (vf.patch_key == patch_key) return &vf;
  }
  return nullptr;
}

const PlanEditor::VariantField* PlanEditor::variant_field(const QString& patch_key) const {
  for (const auto& vf : variant_fields_) {
    if (vf.patch_key == patch_key) return &vf;
  }
  return nullptr;
}

bool PlanEditor::has_field(const QString& key) const { return field(key) != nullptr; }

QString PlanEditor::field_text(const QString& key) const {
  const Field* f = field(key);
  if (!f) return {};
  if (const auto* combo = qobject_cast<QComboBox*>(f->widget)) {
    const int i = combo->currentIndex();
    return i >= 0 && i < f->choices.size() ? f->choices[i] : QString();
  }
  return plain_value(f->kind, qobject_cast<QLineEdit*>(f->widget)->text());
}

bool PlanEditor::edit(const QString& key, const QString& text) {
  Field* f = field(key);
  if (!f || !text_) return false;
  const std::string before = text_->text();
  if (auto* combo = qobject_cast<QComboBox*>(f->widget)) {
    const int i = static_cast<int>(f->choices.indexOf(text));
    if (i < 0) return false;
    combo->setCurrentIndex(i);
  } else if (auto* line = qobject_cast<QLineEdit*>(f->widget)) {
    if (line->isReadOnly()) return false;
    line->setText(text);
  }
  commit(*f);
  return text_->text() != before;
}

std::optional<json> PlanEditor::parse_typed_value(const QString& label, Kind kind, bool optional, const QString& typed,
                                                  QString* error) const {
  if (typed.isEmpty()) {
    if (!optional) {
      *error = tr("%1 is required.").arg(label);
    }
    return std::nullopt;
  }
  try {
    switch (kind) {
      case Kind::Text:
      case Kind::Choice:
        return typed.toStdString();
      case Kind::Year: {
        bool ok = false;
        const int y = typed.toInt(&ok);
        if (!ok || y < 1900 || y > 2200) {
          *error = tr("%1: a four-digit year like 2026.").arg(label);
          return std::nullopt;
        }
        return y;
      }
      case Kind::Integer: {
        bool ok = false;
        const int n = typed.toInt(&ok);
        if (!ok) {
          *error = tr("%1: a whole number.").arg(label);
          return std::nullopt;
        }
        return n;
      }
      case Kind::Money: {
        const Money m = typed_money(typed);
        return m.cents() % 100 == 0 ? std::to_string(m.cents() / 100) : m.to_string();
      }
      case Kind::Rate: {
        const auto r = percent_to_rate(typed);
        if (!r) {
          *error = tr("%1: a percentage like 5 or 2.5.").arg(label);
          return std::nullopt;
        }
        return r->toStdString();
      }
      case Kind::Date: {
        const QDate d = typed_date(typed);
        if (!d.isValid()) {
          *error = tr("%1: a date like 09/05/1961.").arg(label);
          return std::nullopt;
        }
        return d.toString(Qt::ISODate).toStdString();
      }
      case Kind::Flag:
        return typed == QLatin1String("true");
    }
  } catch (const std::exception&) {
    *error = tr("%1: an amount in dollars, like $70,000.").arg(label);
    return std::nullopt;
  }
  return std::nullopt;
}

bool PlanEditor::commit_doc(JsonText next, const QString& success_message) {
  if (!text_) return false;
  try {
    // The whole plan, variants included, must still read.
    if (!merge_held(next)) (void)plans_from_json(next.value());
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  const std::string before = text_->text();
  if (next.text() == before) return true;
  if (staged_mode_) {
    *text_ = std::move(next);
    fill();
    show_message(tr("%1 (staged — click Apply or OK to save).").arg(success_message), false);
    update_dirty();
    return true;
  }
  if (!write_to(path_, next.text())) return false;
  undo_.push_back(before);
  redo_.clear();
  *text_ = std::move(next);
  fill();
  show_message(success_message, false);
  emit saved();
  emit undo_changed();
  return true;
}

std::optional<json> PlanEditor::parse_field(const Field& f, const QString& typed, QString* error) const {
  return parse_typed_value(f.label_text.isEmpty() ? f.key : f.label_text, f.kind, f.optional, typed, error);
}

void PlanEditor::apply_edit(JsonText& next, const Field& f, const std::optional<json>& value) const {
  // lived_with_spouse is meaningful only for mfs: changing the plan's
  // filing status away from mfs clears it in the same edit, so the plan
  // never trips the core validation error.
  if (f.key == QLatin1String("filing_status") && value && value->is_string() &&
      value->get<std::string>() != "mfs") {
    next.remove({std::string("lived_with_spouse")});
  }
  // Wisconsin's carryover starts as a copy of the federal one, so the
  // years the form showed greyed stay as they were.
  if (f.wisconsin && !next.find(kWisconsinCarryover)) {
    const json* federal = next.find(kFederalCarryover);
    next.set(kWisconsinCarryover, federal && federal->is_object() ? *federal : json::object());
  }
  if (value) {
    next.set(f.path, *value);
  } else {
    next.remove(f.path);
    if (f.path.size() == 2 && std::holds_alternative<std::string>(f.path[0])) {
      const std::string& parent_key = std::get<std::string>(f.path[0]);
      if (should_prune_empty_top_level(parent_key)) {
        const json* parent_val = next.find({parent_key});
        if (parent_val && parent_val->is_object() && parent_val->empty()) {
          next.remove({parent_key});
        }
      }
    }
    // The last field of an object cleared (a carryover's last year, the
    // brokerage account's last field): drop the empty object too, so
    // the file says there is none. An empty Wisconsin carryover stays
    // while there is a federal one: it means none, where leaving it out
    // would mean the federal amounts.
    const JsonPath parent(f.path.begin(), f.path.end() - 1);
    const json* federal = next.find(kFederalCarryover);
    const bool keep = f.wisconsin && federal && federal->is_object() && !federal->empty();
    if (!parent.empty() && !keep) {
      if (const json* p = next.find(parent); p && p->is_object() && p->empty()) next.remove(parent);
    }
  }
}

void PlanEditor::apply_variant_edit(JsonText& next, int index, const QString& patch_key,
                                    const std::optional<json>& value) const {
  const JsonPath p = variant_patch_path(index, patch_key);
  if (value) {
    next.set(p, *value);
    return;
  }
  next.remove(p);
  // If a nested object inside patch (e.g. conversions) became empty, prune it.
  if (p.size() > 4) {
    const JsonPath sub_parent(p.begin(), p.end() - 1);
    const json* sub = next.find(sub_parent);
    if (sub && sub->is_object() && sub->empty()) next.remove(sub_parent);
  }
}

void PlanEditor::apply_held(JsonText& next) const {
  for (const auto& [key, typed] : held_) {
    const Field* f = field(key);
    QString err;
    const auto value = f ? parse_field(*f, typed, &err) : std::nullopt;
    if (f && err.isEmpty()) apply_edit(next, *f, value);
  }
}

void PlanEditor::apply_held_variant(JsonText& next) const {
  for (const auto& [key, typed] : held_variant_) {
    const VariantField* vf = variant_field(key);
    QString err;
    const auto value = vf ? parse_typed_value(vf->label_text, vf->kind, true, typed, &err) : std::nullopt;
    if (vf && err.isEmpty()) apply_variant_edit(next, held_variant_index_, key, value);
  }
}

bool PlanEditor::merge_held(JsonText& next) {
  if (held_.empty()) return false;
  try {
    JsonText with = next;
    apply_held(with);
    (void)plans_from_json(with.value());
    next = std::move(with);
  } catch (const std::exception&) {
    return false;
  }
  held_.clear();
  return true;
}

void PlanEditor::clear_held() {
  held_.clear();
  held_variant_.clear();
  missing_.clear();
  missing_variant_.clear();
}

QStringList PlanEditor::missing_fields() const {
  QStringList keys;
  for (const PlanNeed& n : missing_) keys << n.key;
  return keys;
}

QStringList PlanEditor::missing_variant_fields() const {
  QStringList keys;
  for (const PlanNeed& n : missing_variant_) keys << n.key;
  return keys;
}

namespace {

// How a field's label and box show what the plan needs of it. The words
// carry it, so it does not rest on the color.
enum class Mark { None, Required, Missing, Clear };

void mark_field(QWidget* widget, QLabel* label, const QString& label_text, const QString& placeholder, Mark mark) {
  const bool stands_out = mark == Mark::Missing || mark == Mark::Clear;
  if (label) {
    label->setText(mark == Mark::Missing    ? PlanEditor::tr("%1 (required)").arg(label_text)
                   : mark == Mark::Clear    ? PlanEditor::tr("%1 (clear this)").arg(label_text)
                   : mark == Mark::Required ? PlanEditor::tr("%1 *").arg(label_text)
                                            : label_text);
    label->setStyleSheet(stands_out ? QStringLiteral("QLabel { color: #c2660a; font-weight: bold; }") : QString());
  }
  if (auto* line = qobject_cast<QLineEdit*>(widget)) {
    line->setPlaceholderText(mark == Mark::Missing ? PlanEditor::tr("required") : placeholder);
    if (stands_out) {
      line->setStyleSheet(QStringLiteral("QLineEdit { border: 2px solid #c2660a; }"));
    } else if (line->styleSheet().contains(QStringLiteral("#c2660a"))) {
      line->setStyleSheet({});
    }
  }
}

}  // namespace

void PlanEditor::show_needs() {
  missing_.clear();
  missing_variant_.clear();
  if (!text_) return;

  std::vector<PlanNeed> needs;
  try {
    JsonText with = *text_;
    apply_held(with);
    needs = plan_needs(with.value());
  } catch (const std::exception&) {
    needs.clear();
  }
  for (Field& f : fields_) {
    // Carryover and planned sale rows name their own labels, and nothing needs them.
    if (f.years_before_start > 0 || f.plan_year > 0) continue;
    const auto n = std::find_if(needs.begin(), needs.end(), [&](const PlanNeed& x) { return x.key == f.key; });
    Mark mark = Mark::None;
    if (n != needs.end()) {
      if (!n->met && !held_.empty()) {
        mark = n->clear ? Mark::Clear : Mark::Missing;
        missing_.push_back(*n);
      } else if (!n->clear) {
        mark = Mark::Required;
      }
    }
    mark_field(f.widget, f.label, f.label_text, f.placeholder, mark);
    f.needed = mark != Mark::None;
  }
  update_more_options();

  std::vector<PlanNeed> variant_needs;
  const int idx = selected_variant();
  if (!held_variant_.empty() && idx == held_variant_index_ && idx >= 0 && idx < variant_count()) {
    try {
      JsonText with = *text_;
      apply_held_variant(with);
      json merged = with.value();
      const json variant = merged["variants"][static_cast<std::size_t>(idx)];
      merged.erase("variants");
      if (variant.contains("patch")) merged.merge_patch(variant["patch"]);
      variant_needs = plan_needs(merged);
    } catch (const std::exception&) {
      variant_needs.clear();
    }
  }
  for (VariantField& vf : variant_fields_) {
    const auto n = std::find_if(variant_needs.begin(), variant_needs.end(),
                                [&](const PlanNeed& x) { return x.key == vf.patch_key && !x.met; });
    const bool missing = n != variant_needs.end();
    if (missing) missing_variant_.push_back(*n);
    mark_field(vf.widget, vf.label, vf.label_text, vf.placeholder,
               !missing ? Mark::None : (n->clear ? Mark::Clear : Mark::Missing));
  }
}

QString PlanEditor::place_of(const Field& f) const {
  QStringList where;
  if (f.key.startsWith(QStringLiteral("people/")) && people_ > 1) {
    const QString name = field_text(f.key.section(QLatin1Char('/'), 0, 1) + QStringLiteral("/name"));
    if (!name.isEmpty()) where << name;
  }
  for (int i = 0; i < tabs_->count(); ++i) {
    if (i != tabs_->currentIndex() && tabs_->widget(i)->isAncestorOf(f.widget)) {
      where << tr("%1 tab").arg(tabs_->tabText(i));
    }
  }
  return where.isEmpty() ? f.label_text : tr("%1 (%2)").arg(f.label_text, where.join(QStringLiteral(", ")));
}

void PlanEditor::show_held_message(const QString& problem) {
  QStringList fill_in, clear;
  QString cause;
  for (const PlanNeed& n : missing_) {
    const Field* f = field(n.key);
    if (!f) continue;
    (n.clear ? clear : fill_in) << place_of(*f);
    if (const Field* c = field(n.cause); c && cause.isEmpty()) cause = c->label_text;
  }
  for (const PlanNeed& n : missing_variant_) {
    const VariantField* vf = variant_field(n.key);
    if (!vf) continue;
    (n.clear ? clear : fill_in) << vf->label_text;
    if (const VariantField* c = variant_field(n.cause); c && cause.isEmpty()) cause = c->label_text;
  }
  if (fill_in.isEmpty() && clear.isEmpty()) {
    show_message(problem.isEmpty() ? tr("Not saved yet.") : tr("Not saved: %1").arg(problem), true);
    return;
  }
  QStringList parts{tr("Not saved yet.")};
  if (!fill_in.isEmpty()) {
    const QString fields = fill_in.join(QStringLiteral(", "));
    parts << (cause.isEmpty() ? tr("Still needed: %1.").arg(fields) : tr("\"%1\" also needs: %2.").arg(cause, fields));
  }
  if (!clear.isEmpty()) {
    const QString fields = clear.join(QStringLiteral(", "));
    parts << (cause.isEmpty() ? tr("Clear: %1.").arg(fields) : tr("\"%1\" replaces, so clear: %2.").arg(cause, fields));
  }
  message_->setText(parts.join(QLatin1Char(' ')));
  message_->setProperty("error", false);
  message_->setStyleSheet(QStringLiteral("QLabel { color: #c2660a; font-weight: bold; }"));
}

void PlanEditor::go_to(QWidget* field_widget) {
  for (Field& f : fields_) {
    if (f.widget != field_widget || !f.rare || f.seen) continue;
    f.seen = true;  // it can't take the focus while hidden
    update_more_options();
  }
  for (int i = 0; i < tabs_->count(); ++i) {
    if (!tabs_->widget(i)->isAncestorOf(field_widget)) continue;
    tabs_->setCurrentIndex(i);
    if (auto* scroll = qobject_cast<QScrollArea*>(tabs_->widget(i))) scroll->ensureWidgetVisible(field_widget);
  }
  field_widget->setFocus(Qt::OtherFocusReason);
}

bool PlanEditor::commit(Field& f) {
  if (filling_ || !text_) return true;
  QString typed;
  if (!f.widget->isEnabled()) return true;  // a carryover or planned sale row without a start_year
  auto* line = qobject_cast<QLineEdit*>(f.widget);
  if (auto* combo = qobject_cast<QComboBox*>(f.widget)) {
    const int i = combo->currentIndex();
    typed = i >= 0 && i < f.choices.size() ? f.choices[i] : QString();
  } else if (line) {
    if (line->isReadOnly()) return true;
    typed = friendly_value(f.kind, line->text().trimmed());
  }
  const bool was_held = held_.erase(f.key) > 0;
  if (typed == shown(f)) {
    if (line) {
      line->setStyleSheet({});
      if (line->text() != typed) line->setText(typed);  // 70000 -> $70,000
    }
    if (was_held) {
      // Back to the saved value. What is still held may be complete now.
      if (!commit_doc(*text_, tr("Saved the changes that were waiting"))) return false;
      fill();
      if (held_.empty()) {
        show_message(tr("%1 is back to its saved value.").arg(f.label_text), false);
      } else {
        show_held_message();
      }
    }
    update_dirty();
    return true;
  }

  const auto refuse = [&](const QString& why) {
    show_message(why, true);
    if (line) {
      line->setStyleSheet(QStringLiteral("QLineEdit { border: 1px solid #dc3c3d; }"));
    } else {
      fill();  // combo box: snap back to the value on disk
    }
    update_dirty();
    return false;
  };

  QString parse_err;
  const std::optional<json> value = parse_field(f, typed, &parse_err);
  if (!parse_err.isEmpty()) return refuse(parse_err);

  // One of several fields the held edits wait for is held with them, so
  // they are saved (and undone) as one change.
  const bool awaited = std::any_of(missing_.begin(), missing_.end(), [&](const PlanNeed& n) { return n.key == f.key; });
  JsonText next = *text_;
  try {
    apply_edit(next, f, value);
    // The whole plan, variants included, must still read: with the edits
    // held for this one if it completes them, or on its own.
    if (!merge_held(next)) {
      if (awaited && !held_.empty()) {
        JsonText with = next;
        apply_held(with);
        (void)plans_from_json(with.value());  // throws: merge_held just refused it
      }
      (void)plans_from_json(next.value());
    }
  } catch (const std::exception& e) {
    const QString problem = QString::fromUtf8(e.what());
    if (!in_plan_needs(f.key)) return refuse(tr("Not saved: %1").arg(problem));
    // Keep it in the form if it waits on other fields.
    const bool others = !held_.empty();
    held_[f.key] = typed;
    show_needs();
    if (missing_.empty() && !others) {
      held_.erase(f.key);
      show_needs();
      return refuse(tr("Not saved: %1").arg(problem));
    }
    if (line) line->setStyleSheet({});
    show_needs();
    show_held_message(problem);
    update_dirty();
    // From a list, go on to the field it needs. Leaving a text field already
    // moves the focus to where the user chose.
    if (!line && isVisible() && !missing_.empty()) {
      const Field* first = field(missing_.front().key);
      if (first && tabs_->currentWidget()->isAncestorOf(first->widget)) go_to(first->widget);
    }
    return false;
  }
  const std::string before = text_->text();
  if (staged_mode_) {
    *text_ = std::move(next);
    if (line) line->setStyleSheet({});
    fill();
    show_message(tr("Staged %1 (click Apply or OK to save).").arg(f.key), false);
    update_dirty();
    return true;
  }
  if (!write_to(path_, next.text())) return false;
  undo_.push_back(before);
  redo_.clear();
  *text_ = std::move(next);
  if (line) line->setStyleSheet({});
  fill();  // shows the value as stored (e.g. 2.50 -> 2.5)
  show_message(tr("Saved %1.").arg(f.key), false);
  emit saved();
  emit undo_changed();
  return true;
}

bool PlanEditor::commit_pending() {
  if (!text_) return true;
  bool all_ok = true;
  for (auto& f : fields_) {
    if (auto* line = qobject_cast<QLineEdit*>(f.widget)) {
      if (!line->isReadOnly() && line->text() != shown(f)) {
        if (!commit(f)) all_ok = false;
      }
    }
  }
  // Held edits still wait on something: show what, and go there.
  const auto still_held = [&](QWidget* first) {
    show_held_message(message_->text().section(QStringLiteral("Not saved: "), 1));
    if (first && isVisible()) go_to(first);
    update_dirty();
    return false;
  };
  if (!held_.empty()) {
    const Field* first = missing_.empty() ? nullptr : field(missing_.front().key);
    return still_held(first ? first->widget : nullptr);
  }
  const int idx = selected_variant();
  if (idx >= 0 && idx < variant_count()) {
    const auto& v = text_->value()["variants"][static_cast<std::size_t>(idx)];
    const QString saved_name = QString::fromStdString(v.value("name", std::string()));
    // Read first: saving the name refills the form.
    const QString note_typed = variant_note_ ? variant_note_->text() : QString();
    if (variant_name_ && variant_name_->text() != saved_name) {
      if (!rename_variant(idx, variant_name_->text())) all_ok = false;
    }
    if (variant_note_ && idx < variant_count()) {
      if (!set_variant_note(idx, note_typed)) all_ok = false;
    }
    for (auto& vf : variant_fields_) {
      if (auto* line = qobject_cast<QLineEdit*>(vf.widget)) {
        if (!line->isReadOnly() && line->text() != shown_variant_field(idx, vf)) {
          if (!edit_variant_field(idx, vf.patch_key, line->text())) all_ok = false;
        }
      }
    }
    if (!held_variant_.empty()) {
      const VariantField* first = missing_variant_.empty() ? nullptr : variant_field(missing_variant_.front().key);
      return still_held(first ? first->widget : nullptr);
    }
    if (variant_patch_ && variant_patch_->toPlainText() != variant_patch_saved_) {
      try {
        const json parsed = json::parse(variant_patch_->toPlainText().toStdString());
        if (!parsed.is_object()) {
          show_message(tr("Variant patch must be a JSON object."), true);
          all_ok = false;
        } else if (!set_variant_patch(idx, parsed)) {
          all_ok = false;
        }
      } catch (const std::exception& e) {
        show_message(tr("Patch JSON is not valid: %1").arg(QString::fromUtf8(e.what())), true);
        all_ok = false;
      }
    }
  }
  update_dirty();
  return staged_mode_ ? all_ok : (all_ok && !dirty_);
}

void PlanEditor::revert_pending() {
  if (!text_) return;
  clear_held();
  fill();
  show_message(tr("Reverted unsaved changes."), false);
}

void PlanEditor::begin_staged_session() {
  staged_mode_ = true;
  if (staged_baseline_) {
    if (!staged_baseline_->empty()) secure_zero(staged_baseline_->data(), staged_baseline_->size());
    staged_baseline_.reset();
  }
  if (text_) {
    staged_baseline_ = text_->text();
  }
  update_dirty();
}

bool PlanEditor::has_staged_changes() const {
  if (!staged_mode_ || !text_ || !staged_baseline_) return false;
  return text_->text() != *staged_baseline_;
}

bool PlanEditor::apply_staged() {
  if (!text_) return true;
  if (!commit_pending()) return false;
  if (!staged_mode_) return true;
  if (staged_baseline_ && text_->text() != *staged_baseline_) {
    if (!write_to(path_, text_->text())) return false;
    undo_.push_back(*staged_baseline_);
    redo_.clear();
    if (!staged_baseline_->empty()) secure_zero(staged_baseline_->data(), staged_baseline_->size());
    staged_baseline_ = text_->text();
    show_message(tr("Applied changes to plan."), false);
    update_dirty();
    emit saved();
    emit undo_changed();
  } else {
    update_dirty();
  }
  return true;
}

void PlanEditor::discard_staged() {
  const bool was_staged = staged_mode_;
  staged_mode_ = false;
  clear_held();
  if (was_staged && staged_baseline_) {
    try {
      auto restored = std::make_unique<JsonText>(std::string(*staged_baseline_));
      if (text_) text_->wipe();
      text_ = std::move(restored);
      for (const auto& f : fields_) {
        if (auto* line = qobject_cast<QLineEdit*>(f.widget)) line->setStyleSheet({});
      }
      fill();
      show_message(tr("Discarded unapplied edits."), false);
    } catch (const std::exception&) {
      // Fall back to reloading from disk if baseline parse ever failed.
      if (!path_.isEmpty()) load(path_);
    }
  } else if (text_) {
    for (const auto& f : fields_) {
      if (auto* line = qobject_cast<QLineEdit*>(f.widget)) line->setStyleSheet({});
    }
    fill();
  }
  if (staged_baseline_) {
    if (!staged_baseline_->empty()) secure_zero(staged_baseline_->data(), staged_baseline_->size());
    staged_baseline_.reset();
  }
  update_dirty();
}

void PlanEditor::end_staged_session() {
  staged_mode_ = false;
  if (staged_baseline_) {
    if (!staged_baseline_->empty()) secure_zero(staged_baseline_->data(), staged_baseline_->size());
    staged_baseline_.reset();
  }
  update_dirty();
}

bool PlanEditor::save_as(const QString& target_path) {
  if (!text_ || target_path.isEmpty()) return false;
  if (dirty_ && !commit_pending()) return false;
  if (!write_to(target_path, text_->text())) return false;
  path_ = QFileInfo(target_path).absoluteFilePath();
  show_message(tr("Saved as %1.").arg(QFileInfo(target_path).fileName()), false);
  emit saved();
  return true;
}

bool PlanEditor::save_as_encrypted(const QString& target_path, const SecureBuffer& passphrase, KdfProfile profile) {
  if (!text_ || target_path.isEmpty()) return false;
  if (dirty_ && !commit_pending()) return false;
  try {
    const std::string envelope = encrypt_plan_text(text_->text(), passphrase, profile);
    write_file_atomic_private(QFile::encodeName(target_path).toStdString(), envelope);
  } catch (const std::exception& e) {
    show_message(tr("Could not save encrypted plan: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  path_ = QFileInfo(target_path).absoluteFilePath();
  set_encryption(true, &passphrase, profile);
  show_message(tr("Saved encrypted plan as %1.").arg(QFileInfo(target_path).fileName()), false);
  emit saved();
  return true;
}

bool PlanEditor::save_as_plain(const QString& target_path) {
  if (!text_ || target_path.isEmpty()) return false;
  if (dirty_ && !commit_pending()) return false;
  const bool was_enc = encrypted_;
  encrypted_ = false;
  const bool ok = write_to(target_path, text_->text());
  if (!ok) {
    encrypted_ = was_enc;
    return false;
  }
  set_encryption(false, nullptr, kdf_profile_);
  path_ = QFileInfo(target_path).absoluteFilePath();
  show_message(tr("Saved as %1.").arg(QFileInfo(target_path).fileName()), false);
  emit saved();
  return true;
}

bool PlanEditor::remove_brokerage() {
  if (!text_ || !text_->value().contains("brokerage")) return false;
  JsonText next = *text_;
  try {
    next.remove({std::string("brokerage")});
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Removed brokerage account."));
}

int PlanEditor::cash_bucket_count() const {
  if (!text_ || !text_->value().contains("cash_buckets") || !text_->value()["cash_buckets"].is_array()) return 0;
  return static_cast<int>(text_->value()["cash_buckets"].size());
}

bool PlanEditor::set_cash_bucket(const QString& name, const QString& balance, const QString& interest_rate_pct,
                                 const QString& tax_treatment, bool state_tax_exempt, int withdrawal_priority,
                                 bool exclude_from_withdrawals, const QString& accrued_interest) {
  if (!text_) return false;
  const QString trimmed_name = name.trimmed();
  if (trimmed_name.isEmpty()) {
    show_message(tr("Cash bucket name is required."), true);
    return false;
  }
  QString err;
  const auto bal_val = parse_typed_value(tr("Balance"), Kind::Money, true, balance.trimmed(), &err);
  if (!err.isEmpty()) {
    show_message(err, true);
    return false;
  }
  const auto rate_val = parse_typed_value(tr("Interest rate %"), Kind::Rate, true, interest_rate_pct.trimmed(), &err);
  if (!err.isEmpty()) {
    show_message(err, true);
    return false;
  }
  const QString tt = tax_treatment.trimmed().isEmpty() ? QStringLiteral("ordinary") : tax_treatment.trimmed();
  json entry = {{"name", trimmed_name.toStdString()},
                {"balance", bal_val ? *bal_val : json("0")},
                {"interest_rate", rate_val ? *rate_val : json("0")},
                {"tax_treatment", tt.toStdString()}};
  if (tt == QStringLiteral("municipal") && state_tax_exempt) {
    entry["state_tax_exempt"] = true;
  }
  if (withdrawal_priority != 0) {
    entry["withdrawal_priority"] = withdrawal_priority;
  }
  if (exclude_from_withdrawals) {
    entry["exclude_from_withdrawals"] = true;
  }
  if (tt == QStringLiteral("i_bond") && !accrued_interest.trimmed().isEmpty()) {
    const auto acc_val = parse_typed_value(tr("Accrued interest"), Kind::Money, true, accrued_interest.trimmed(), &err);
    if (!err.isEmpty()) {
      show_message(err, true);
      return false;
    }
    if (acc_val && acc_val->is_string() && acc_val->get<std::string>() != "0") {
      entry["accrued_interest"] = *acc_val;
    }
  }
  JsonText next = *text_;
  try {
    if (next.value().contains("cash_balance")) next.remove({std::string("cash_balance")});
    if (next.value().contains("cash_return")) next.remove({std::string("cash_return")});
    if (next.value().contains("cash_buckets") && next.value()["cash_buckets"].is_array()) {
      const auto& arr = next.value()["cash_buckets"];
      std::optional<std::size_t> found;
      for (std::size_t i = 0; i < arr.size(); ++i) {
        if (arr[i].is_object() && arr[i].value("name", std::string()) == trimmed_name.toStdString()) {
          found = i;
          break;
        }
      }
      if (found) {
        next.set({std::string("cash_buckets"), *found}, entry);
      } else {
        next.set({std::string("cash_buckets"), arr.size()}, entry);
      }
    } else {
      next.set({std::string("cash_buckets")}, json::array({entry}));
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Saved cash bucket \"%1\".").arg(trimmed_name));
}

bool PlanEditor::remove_cash_bucket(const QString& name) {
  if (!text_ || !text_->value().contains("cash_buckets") || !text_->value()["cash_buckets"].is_array()) return false;
  const std::string target = name.trimmed().toStdString();
  const auto& arr = text_->value()["cash_buckets"];
  std::optional<std::size_t> found;
  for (std::size_t i = 0; i < arr.size(); ++i) {
    if (arr[i].is_object() && arr[i].value("name", std::string()) == target) {
      found = i;
      break;
    }
  }
  if (!found) return false;
  JsonText next = *text_;
  try {
    next.remove({std::string("cash_buckets"), *found});
    const json* after = next.find({std::string("cash_buckets")});
    if (after && after->is_array() && after->empty()) next.remove({std::string("cash_buckets")});
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Removed cash bucket \"%1\".").arg(name.trimmed()));
}

int PlanEditor::magi_history_count() const {
  if (!text_ || !text_->value().contains("magi_history") || !text_->value()["magi_history"].is_object()) return 0;
  return static_cast<int>(text_->value()["magi_history"].size());
}

bool PlanEditor::set_magi_history(int year, const QString& magi, const QString& filing_status,
                                  std::optional<bool> lived_with_spouse) {
  if (!text_) return false;
  QString err;
  const auto money_val = parse_typed_value(tr("MAGI"), Kind::Money, false, magi.trimmed(), &err);
  if (!err.isEmpty() || !money_val) {
    show_message(err.isEmpty() ? tr("MAGI is required.") : err, true);
    return false;
  }
  json entry = {{"magi", *money_val}, {"filing_status", filing_status.trimmed().toStdString()}};
  if (lived_with_spouse) entry["lived_with_spouse"] = *lived_with_spouse;
  JsonText next = *text_;
  try {
    next.set({std::string("magi_history"), std::to_string(year)}, entry);
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Saved MAGI history for %1.").arg(year));
}

bool PlanEditor::remove_magi_history(int year) {
  if (!text_) return false;
  const JsonPath p = {std::string("magi_history"), std::to_string(year)};
  if (!text_->find(p)) return false;
  JsonText next = *text_;
  try {
    next.remove(p);
    const json* m = next.find({std::string("magi_history")});
    if (m && m->is_object() && m->empty()) next.remove({std::string("magi_history")});
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Removed MAGI history for %1.").arg(year));
}

int PlanEditor::variant_count() const {
  if (!text_ || !text_->value().contains("variants") || !text_->value()["variants"].is_array()) return 0;
  return static_cast<int>(text_->value()["variants"].size());
}

int PlanEditor::selected_variant() const { return variant_list_ ? variant_list_->currentRow() : -1; }

void PlanEditor::select_variant(int index) {
  if (!variant_list_ || index < 0 || index >= variant_list_->count()) return;
  variant_list_->setCurrentRow(index);
}

QString PlanEditor::add_choice_variant(const QString& name, const PlanChoice& choice) {
  return add_named_variant(name, [&](const json& doc) { return choice_patch(doc, choice); });
}

QString PlanEditor::add_ages_variant(const QString& name, const std::vector<AgeYM>& claim_ages,
                                     const std::optional<AgeYM>& survivor_age) {
  return add_named_variant(name, [&](const json& doc) { return ages_patch(doc, claim_ages, survivor_age); });
}

QString PlanEditor::add_named_variant(const QString& name, const std::function<json(const json&)>& patch) {
  if (!text_ || is_dirty()) return {};
  QStringList used;
  if (const auto it = text_->value().find("variants"); it != text_->value().end() && it->is_array()) {
    for (const auto& v : *it) {
      if (v.is_object() && v.contains("name") && v["name"].is_string()) {
        used << QString::fromStdString(v["name"].get<std::string>());
      }
    }
  }
  QString free = name;
  for (int n = 2; used.contains(free, Qt::CaseInsensitive); ++n) free = QStringLiteral("%1 %2").arg(name).arg(n);
  try {
    return add_variant(free, patch(text_->value())) ? free : QString();
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return {};
  }
}

std::optional<json> PlanEditor::stress_settings() const {
  if (!text_ || !text_->value().is_object()) return std::nullopt;
  const auto it = text_->value().find("stress_test");
  return it == text_->value().end() ? json(nullptr) : *it;
}

bool PlanEditor::set_stress_settings(const json& settings) {
  if (!text_ || is_dirty()) return false;
  const JsonPath path = {std::string("stress_test")};
  JsonText next = *text_;
  try {
    if (!settings.is_null()) {
      next.set(path, settings);
    } else if (next.find(path)) {
      next.remove(path);
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Saved the stress test settings."));
}

QByteArray PlanEditor::base_fingerprint() const {
  if (!text_ || !text_->value().is_object()) return {};
  json base = text_->value();
  base.erase("variants");
  base.erase("stress_test");  // changes no figures
  return QCryptographicHash::hash(QByteArray::fromStdString(base.dump()), QCryptographicHash::Sha256);
}

bool PlanEditor::add_variant(const QString& name, const json& patch) {
  if (!text_) return false;
  const QString trimmed = name.trimmed();
  if (trimmed.isEmpty()) {
    show_message(tr("Variant name is required."), true);
    return false;
  }
  if (!patch.is_object()) {
    show_message(tr("Variant patch must be a JSON object."), true);
    return false;
  }
  json entry = {{"name", trimmed.toStdString()}, {"patch", patch}};
  JsonText next = *text_;
  const int new_index = variant_count();
  try {
    if (text_->value().contains("variants") && text_->value()["variants"].is_array()) {
      next.set({std::string("variants"), static_cast<std::size_t>(new_index)}, entry);
    } else {
      next.set({std::string("variants")}, json::array({entry}));
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  if (!commit_doc(std::move(next), tr("Added variant \"%1\".").arg(trimmed))) return false;
  select_variant(new_index);
  return true;
}

bool PlanEditor::duplicate_variant(int index) {
  if (!text_ || index < 0 || index >= variant_count()) return false;
  const auto& src = text_->value()["variants"][static_cast<std::size_t>(index)];
  const QString base_name = QString::fromStdString(src.value("name", std::string("variant")));
  const json patch = src.contains("patch") ? src["patch"] : json::object();
  // The note is about the original, so the copy starts without one.
  return add_variant(tr("%1 (copy)").arg(base_name), patch);
}

bool PlanEditor::remove_variant(int index) {
  if (!text_ || index < 0 || index >= variant_count()) return false;
  held_variant_.clear();
  JsonText next = *text_;
  try {
    next.remove({std::string("variants"), static_cast<std::size_t>(index)});
    const json* arr = next.find({std::string("variants")});
    if (arr && arr->is_array() && arr->empty()) next.remove({std::string("variants")});
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Removed variant."));
}

bool PlanEditor::rename_variant(int index, const QString& name) {
  if (!text_ || index < 0 || index >= variant_count()) return false;
  const QString trimmed = name.trimmed();
  if (trimmed.isEmpty()) {
    show_message(tr("Variant name is required."), true);
    if (variant_name_) variant_name_->setStyleSheet(QStringLiteral("QLineEdit { border: 1px solid #dc3c3d; }"));
    update_dirty();
    return false;
  }
  const std::string current = text_->value()["variants"][static_cast<std::size_t>(index)].value("name", std::string());
  if (trimmed.toStdString() == current) {
    if (variant_name_) variant_name_->setStyleSheet({});
    update_dirty();
    return true;
  }
  JsonText next = *text_;
  try {
    next.set({std::string("variants"), static_cast<std::size_t>(index), std::string("name")}, trimmed.toStdString());
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Renamed variant to \"%1\".").arg(trimmed));
}

bool PlanEditor::set_variant_note(int index, const QString& note) {
  if (!text_ || index < 0 || index >= variant_count()) return false;
  const auto& v = text_->value()["variants"][static_cast<std::size_t>(index)];
  const std::string typed = note.trimmed().toStdString();
  if (typed == v.value("description", std::string())) {
    update_dirty();
    return true;
  }
  JsonText next = *text_;
  const JsonPath path{std::string("variants"), static_cast<std::size_t>(index), std::string("description")};
  try {
    if (typed.empty()) {
      next.remove(path);
    } else {
      next.set(path, typed);
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Saved the variant's note."));
}

bool PlanEditor::make_variant_base(int index) {
  if (!text_ || index < 0 || index >= variant_count()) return false;
  if (has_held_edits()) {
    show_message(tr("Finish or revert the changes that are waiting before changing the base plan."), true);
    return false;
  }
  const QString name =
      QString::fromStdString(text_->value()["variants"][static_cast<std::size_t>(index)].value("name", std::string()));
  JsonText next = *text_;
  try {
    const json swapped = with_variant_as_base(text_->value(), static_cast<std::size_t>(index));
    // Field by field, so what doesn't change keeps its place in the file.
    std::vector<std::string> gone;
    for (const auto& [key, value] : text_->value().items()) {
      if (!swapped.contains(key)) gone.push_back(key);
    }
    for (const std::string& key : gone) next.remove({key});
    for (const auto& [key, value] : swapped.items()) {
      const json* now = next.find({key});
      if (!now || *now != value) next.set({key}, value);
    }
  } catch (const std::exception& e) {
    show_message(tr("The base plan was not changed: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("\"%1\" is now the base plan.").arg(name));
}

bool PlanEditor::set_variant_patch(int index, const json& patch) {
  if (!text_ || index < 0 || index >= variant_count()) return false;
  if (!patch.is_object()) {
    show_message(tr("Variant patch must be a JSON object."), true);
    return false;
  }
  JsonText next = *text_;
  try {
    next.set({std::string("variants"), static_cast<std::size_t>(index), std::string("patch")}, patch);
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  held_variant_.clear();  // the patch says it all
  return commit_doc(std::move(next), tr("Saved variant patch."));
}

bool PlanEditor::edit_variant_field(int index, const QString& patch_key, const QString& text) {
  if (!text_ || index < 0 || index >= variant_count()) return false;
  const VariantField* vf = variant_field(patch_key);
  if (!vf) return false;
  const QString trimmed = text.trimmed();
  // Amounts by year are an object: edited in the file or the patch JSON, never replaced here.
  if (const json* cur = text_->find(variant_patch_path(index, patch_key)); cur && cur->is_object()) {
    show_message(tr("Not saved: %1 is given by year; edit it in the file.").arg(patch_key), true);
    update_dirty();
    return false;
  }
  QString err;
  const std::optional<json> val = parse_typed_value(patch_key, vf->kind, true, trimmed, &err);
  if (!err.isEmpty()) {
    show_message(err, true);
    if (auto* line = qobject_cast<QLineEdit*>(vf->widget)) {
      line->setStyleSheet(QStringLiteral("QLineEdit { border: 1px solid #dc3c3d; }"));
    }
    update_dirty();
    return false;
  }
  if (auto* line = qobject_cast<QLineEdit*>(vf->widget); line && index == selected_variant()) {
    line->setText(friendly_value(vf->kind, trimmed));  // 70000 -> $70,000
  }
  if (index != held_variant_index_) held_variant_.clear();
  held_variant_index_ = index;
  held_variant_.erase(patch_key);
  const bool others = !held_variant_.empty();
  const auto reads = [](const JsonText& doc, QString* problem) {
    try {
      (void)plans_from_json(doc.value());
      return true;
    } catch (const std::exception& e) {
      *problem = QString::fromUtf8(e.what());
      return false;
    }
  };
  JsonText next = *text_;
  QString problem;
  try {
    apply_variant_edit(next, index, patch_key, val);
    JsonText with = next;
    if (others) apply_held_variant(with);
    if (others && reads(with, &problem)) {
      held_variant_.clear();
      next = std::move(with);
    } else if (!reads(next, &problem)) {
      // Keep it in the form if it waits on other fields.
      if (index == selected_variant() && in_plan_needs(patch_key)) held_variant_[patch_key] = friendly_value(vf->kind, trimmed);
      show_needs();
      if (!held_variant_.empty() && (others || !missing_variant_.empty())) {
        show_held_message(problem);
        update_dirty();
        if (qobject_cast<QComboBox*>(vf->widget) && isVisible() && !missing_variant_.empty()) {
          go_to(variant_field(missing_variant_.front().key)->widget);
        }
        return false;
      }
      held_variant_.clear();
      if (qobject_cast<QComboBox*>(vf->widget)) fill_selected_variant();  // back to the saved choice
      show_needs();
      show_message(tr("Not saved: %1").arg(problem), true);
      update_dirty();
      return false;
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  if (next.text() == text_->text()) {  // back to the saved value
    fill_selected_variant();
    if (!held_variant_.empty()) show_held_message();
    return true;
  }
  return commit_doc(std::move(next), tr("Saved variant %1.").arg(patch_key));
}

QString PlanEditor::variant_field_text(int index, const QString& patch_key) const {
  const VariantField* vf = variant_field(patch_key);
  if (!vf) return {};
  return plain_value(vf->kind, shown_variant_field(index, *vf));
}

void PlanEditor::add_by_year_button(QFormLayout* form, QWidget* parent, const QString& label, QWidget* line,
                                    const QString& key, bool variant) {
  auto* row = new QWidget(parent);
  auto* h = new QHBoxLayout(row);
  h->setContentsMargins(0, 0, 0, 0);
  h->addWidget(line, 1);
  auto* button = new QPushButton(tr("By year..."), row);
  button->setObjectName((variant ? QStringLiteral("by_year/variant_patch/") : QStringLiteral("by_year/")) + key);
  button->setToolTip(tr("Use one amount every year, or an amount for each year"));
  h->addWidget(button);
  form->addRow(label, row);
  connect(button, &QPushButton::clicked, this, [this, key, variant] {
    if (variant) {
      const int idx = selected_variant();
      if (idx >= 0) edit_yearly_amount(key, idx);
    } else {
      edit_yearly_amount(key);
    }
  });
}

nlohmann::json PlanEditor::yearly_amount(const QString& key) const {
  const json* v = text_ ? text_->find(parse_key(key)) : nullptr;
  return v ? *v : json();
}

nlohmann::json PlanEditor::variant_yearly_amount(int index, const QString& patch_key) const {
  if (!text_ || index < 0 || index >= variant_count()) return json();
  const json* v = text_->find(variant_patch_path(index, patch_key));
  return v ? *v : json();
}

bool PlanEditor::write_yearly_amount(const JsonPath& path, const nlohmann::json& value, const QString& what) {
  if (!text_) return false;
  if (!value.is_null() && !value.is_string() && !value.is_object()) {
    show_message(tr("Not saved: %1 is an amount or amounts by year.").arg(what), true);
    return false;
  }
  const json* cur = text_->find(path);
  const json before_value = cur ? *cur : json();
  if (before_value == value || (value.is_null() && !cur)) {
    fill();
    return true;
  }
  JsonText next = *text_;
  try {
    if (value.is_null()) {
      next.remove(path);
      // Prune containers the removal emptied, as clearing the field by hand does:
      // a top-level object such as recurring_income, or an object inside a
      // variant's patch such as variants[i]/patch/recurring_income.
      if (path.size() >= 2) {
        JsonPath parent_path(path.begin(), path.end() - 1);
        const json* parent_val = next.find(parent_path);
        const bool empty = parent_val && parent_val->is_object() && parent_val->empty();
        if (empty && parent_path.size() == 1 && std::holds_alternative<std::string>(parent_path[0]) &&
            should_prune_empty_top_level(std::get<std::string>(parent_path[0]))) {
          next.remove(parent_path);
        } else if (empty && parent_path.size() >= 4 && std::holds_alternative<std::string>(parent_path[0]) &&
                   std::get<std::string>(parent_path[0]) == "variants") {
          next.remove(parent_path);
        }
      }
    } else {
      next.set(path, value);
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Saved %1.").arg(what));
}

bool PlanEditor::set_yearly_amount(const QString& key, const nlohmann::json& value) {
  const Field* f = field(key);
  if (!f || f->kind != Kind::Money) {
    show_message(tr("Not saved: %1 is not an amount field.").arg(key), true);
    return false;
  }
  return write_yearly_amount(f->path, value, key);
}

bool PlanEditor::set_variant_yearly_amount(int index, const QString& patch_key, const nlohmann::json& value) {
  const VariantField* vf = variant_field(patch_key);
  if (!text_ || index < 0 || index >= variant_count() || !vf || vf->kind != Kind::Money) {
    show_message(tr("Not saved: no variant amount field %1.").arg(patch_key), true);
    return false;
  }
  return write_yearly_amount(variant_patch_path(index, patch_key), value,
                             tr("variant %1").arg(patch_key));
}

bool PlanEditor::edit_yearly_amount(const QString& key, int variant) {
  if (!text_) return false;
  if (dirty_ && !commit_pending()) {
    // Held edits may be waiting for this very amount; anything else unsaved is refused.
    const bool only_held = has_held_edits() && std::all_of(fields_.begin(), fields_.end(), [&](const Field& f) {
      const auto* line = qobject_cast<QLineEdit*>(f.widget);
      return !line || line->isReadOnly() || held_.count(f.key) || line->text() == shown(f);
    });
    if (!only_held) return false;
  }
  const json current = variant >= 0 ? variant_yearly_amount(variant, key) : yearly_amount(key);
  if (!current.is_null() && !current.is_string() && !current.is_object()) return false;
  QString label = key;
  if (variant >= 0) label = tr("Variant %1").arg(key);
  YearlyAmountDialog dialog(label, current.is_null() ? nullptr : &current, this);
  if (dialog.exec() != QDialog::Accepted) return false;
  const json& result = dialog.result();
  const json before = current.is_null() ? json() : current;
  if (result == before) return false;
  return variant >= 0 ? set_variant_yearly_amount(variant, key, result) : set_yearly_amount(key, result);
}

std::vector<int> PlanEditor::ssa44_override_years() const {
  std::vector<int> years;
  const json* a = text_ ? text_->find({std::string("ssa44_override_years")}) : nullptr;
  if (a && a->is_array()) {
    for (const auto& v : *a) {
      if (v.is_number_integer()) years.push_back(v.get<int>());
    }
  }
  std::sort(years.begin(), years.end());
  return years;
}

void PlanEditor::fill_ssa44() {
  if (!ssa44_list_) return;
  const bool prev_filling = filling_;
  filling_ = true;
  ssa44_list_->clear();
  for (const int y : ssa44_override_years()) {
    auto* item = new QListWidgetItem(QString::number(y), ssa44_list_);
    item->setData(Qt::UserRole, y);
  }
  if (ssa44_remove_) ssa44_remove_->setEnabled(ssa44_list_->count() > 0);
  filling_ = prev_filling;
}

bool PlanEditor::add_ssa44_override_year(int year) {
  if (!text_) return false;
  std::vector<int> years = ssa44_override_years();
  if (std::find(years.begin(), years.end(), year) != years.end()) {
    show_message(tr("%1 is already a Form SSA-44 override year.").arg(year), true);
    return false;
  }
  years.push_back(year);
  std::sort(years.begin(), years.end());
  JsonText next = *text_;
  try {
    next.set({std::string("ssa44_override_years")}, years);
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Added Form SSA-44 override year %1.").arg(year));
}

bool PlanEditor::remove_ssa44_override_year(int year) {
  if (!text_) return false;
  std::vector<int> years = ssa44_override_years();
  const auto it = std::find(years.begin(), years.end(), year);
  if (it == years.end()) {
    show_message(tr("%1 is not a Form SSA-44 override year.").arg(year), true);
    return false;
  }
  years.erase(it);
  JsonText next = *text_;
  try {
    if (years.empty()) {
      next.remove({std::string("ssa44_override_years")});
    } else {
      next.set({std::string("ssa44_override_years")}, years);
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Removed Form SSA-44 override year %1.").arg(year));
}

bool PlanEditor::write_to(const QString& target, const std::string& text) {
  if (encrypted_) {
    if (!passphrase_) {
      show_message(tr("Cannot save encrypted plan without an unlocked passphrase."), true);
      return false;
    }
    try {
      const std::string envelope = encrypt_plan_text(text, *passphrase_, kdf_profile_);
      write_file_atomic_private(QFile::encodeName(target).toStdString(), envelope);
      return true;
    } catch (const std::exception& e) {
      show_message(tr("Could not save %1: %2").arg(QFileInfo(target).fileName(), QString::fromUtf8(e.what())), true);
      return false;
    }
  }
  QSaveFile out(target);
  if (!out.open(QIODevice::WriteOnly) ||
      out.write(text.data(), static_cast<qint64>(text.size())) != static_cast<qint64>(text.size()) || !out.commit()) {
    show_message(tr("Could not save %1: %2").arg(target, out.errorString()), true);
    return false;
  }
  return true;
}

void PlanEditor::undo() {
  if (undo_.empty() || !text_) return;
  const std::string target = undo_.back();
  if (!write_to(path_, target)) return;
  clear_held();
  redo_.push_back(text_->text());
  undo_.pop_back();
  *text_ = JsonText(target);
  fill();
  show_message(tr("Undone."), false);
  emit saved();
  emit undo_changed();
}

void PlanEditor::redo() {
  if (redo_.empty() || !text_) return;
  const std::string target = redo_.back();
  if (!write_to(path_, target)) return;
  clear_held();
  undo_.push_back(text_->text());
  redo_.pop_back();
  *text_ = JsonText(target);
  fill();
  show_message(tr("Redone."), false);
  emit saved();
  emit undo_changed();
}

void PlanEditor::build_events_tab(QVBoxLayout* layout) {
  QWidget* parent = layout->parentWidget();

  // Section 1: Pre-existing mortgages
  auto* mort_box = new QGroupBox(tr("Existing mortgages (before start year)"), parent);
  auto* mort_v = new QVBoxLayout(mort_box);
  auto* mort_hint = new QLabel(
      tr("Optional mortgages already active before the plan starts. Annual P&I payments amortize automatically "
         "until paid off or settled by a home sale / mortgage payoff event."),
      mort_box);
  mort_hint->setWordWrap(true);
  mort_v->addWidget(mort_hint);

  mortgage_list_ = new QListWidget(mort_box);
  mortgage_list_->setObjectName(QStringLiteral("mortgage_list"));
  mortgage_list_->setMaximumHeight(88);
  mortgage_list_->setToolTip(tr("Pre-existing mortgages active before First year. Select a mortgage to edit or remove it."));
  mort_v->addWidget(mortgage_list_);

  auto* mort_form = new QFormLayout();
  mort_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  mort_form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  mortgage_id_ = new QLineEdit(mort_box);
  mortgage_id_->setObjectName(QStringLiteral("mortgage_id"));
  mortgage_id_->setPlaceholderText(tr("primary"));
  mortgage_id_->setToolTip(tr("Unique identifier for this mortgage (e.g. primary). Referenced by home_sale or mortgage_payoff events."));
  mort_form->addRow(tr("Mortgage ID"), mortgage_id_);
  mortgage_principal_ = new QLineEdit(mort_box);
  mortgage_principal_->setObjectName(QStringLiteral("mortgage_principal"));
  mortgage_principal_->setPlaceholderText(tr("300000"));
  mortgage_principal_->setToolTip(tr("Remaining loan principal balance in dollars as of December 31 before First year."));
  mort_form->addRow(tr("Remaining principal"), mortgage_principal_);
  mortgage_rate_ = new QLineEdit(mort_box);
  mortgage_rate_->setObjectName(QStringLiteral("mortgage_rate"));
  mortgage_rate_->setPlaceholderText(tr("4.5"));
  mortgage_rate_->setToolTip(tr("Fixed annual mortgage interest rate as a percentage (e.g. 4.5 for 4.5%). Interest counts toward Schedule A mortgage interest."));
  mort_form->addRow(tr("Interest rate %"), mortgage_rate_);
  mortgage_term_ = new QLineEdit(mort_box);
  mortgage_term_->setObjectName(QStringLiteral("mortgage_term"));
  mortgage_term_->setPlaceholderText(tr("15"));
  mortgage_term_->setToolTip(tr("Remaining amortization term in whole years (e.g. 15 or 30)."));
  mort_form->addRow(tr("Remaining term (years)"), mortgage_term_);
  mort_v->addLayout(mort_form);

  auto* mort_btns = new QHBoxLayout();
  auto* mort_add = new QPushButton(tr("Add / update mortgage"), mort_box);
  mort_add->setObjectName(QStringLiteral("mortgage_add"));
  mort_add->setToolTip(tr("Add a new pre-existing mortgage or update the mortgage with the matching Mortgage ID."));
  mortgage_remove_ = new QPushButton(tr("Remove selected"), mort_box);
  mortgage_remove_->setObjectName(QStringLiteral("mortgage_remove"));
  mortgage_remove_->setToolTip(tr("Remove the selected pre-existing mortgage from the plan."));
  mort_btns->addWidget(mort_add);
  mort_btns->addWidget(mortgage_remove_);
  mort_btns->addStretch(1);
  mort_v->addLayout(mort_btns);
  layout->addWidget(mort_box);

  connect(mortgage_list_, &QListWidget::currentRowChanged, this, [this](int row) {
    if (mortgage_remove_) mortgage_remove_->setEnabled(row >= 0);
    if (!text_ || row < 0 || !text_->value().contains("mortgages") || !text_->value()["mortgages"].is_array()) return;
    const auto& arr = text_->value()["mortgages"];
    if (static_cast<std::size_t>(row) >= arr.size()) return;
    const auto& m = arr[static_cast<std::size_t>(row)];
    mortgage_id_->setText(QString::fromStdString(m.value("id", std::string())));
    mortgage_principal_->setText(m.contains("principal") && m["principal"].is_string()
                                     ? QString::fromStdString(m["principal"].get<std::string>())
                                     : QString());
    mortgage_rate_->setText(m.contains("annual_rate") && m["annual_rate"].is_string()
                                ? rate_to_percent(QString::fromStdString(m["annual_rate"].get<std::string>()))
                                : QString());
    mortgage_term_->setText(QString::number(m.value("term_years", 30)));
  });
  connect(mort_add, &QPushButton::clicked, this, [this] {
    bool ok = false;
    const int term = mortgage_term_->text().trimmed().toInt(&ok);
    if (!ok || term <= 0) {
      show_message(tr("Mortgage term must be a positive whole number of years."), true);
      return;
    }
    add_or_update_mortgage(mortgage_id_->text(), mortgage_principal_->text(), mortgage_rate_->text(), term);
  });
  connect(mortgage_remove_, &QPushButton::clicked, this, [this] {
    if (mortgage_list_) remove_mortgage(mortgage_list_->currentRow());
  });

  // Section 2: Real estate & one-off life events
  auto* ev_box = new QGroupBox(tr("Real estate && one-off life events"), parent);
  auto* ev_v = new QVBoxLayout(ev_box);
  auto* ev_hint = new QLabel(
      tr("Model home purchases, home sales (with IRC 121 $250K/$500K primary-residence exclusion), downsizing "
         "(pair a sale and purchase in the same year), early mortgage payoffs, large one-off expenses/inflows, "
         "and cash-to-brokerage deployments."),
      ev_box);
  ev_hint->setWordWrap(true);
  ev_v->addWidget(ev_hint);

  event_list_ = new QListWidget(ev_box);
  event_list_->setObjectName(QStringLiteral("life_event_list"));
  event_list_->setMaximumHeight(112);
  event_list_->setToolTip(tr("Configured real estate and one-off life events. Select an event to edit, update, or remove it."));
  ev_v->addWidget(event_list_);

  auto* ev_form = new QFormLayout();
  ev_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  ev_form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  event_year_ = new QLineEdit(ev_box);
  event_year_->setObjectName(QStringLiteral("event_year"));
  event_year_->setPlaceholderText(tr("2028"));
  event_year_->setToolTip(tr("Four-digit calendar year when this life event occurs (must be within the plan's start and end years)."));
  ev_form->addRow(tr("Year"), event_year_);

  event_label_ = new QLineEdit(ev_box);
  event_label_->setObjectName(QStringLiteral("event_label"));
  event_label_->setPlaceholderText(tr("Downsize primary home"));
  event_label_->setToolTip(tr("Short plain-English description of this event shown in lists and reports."));
  ev_form->addRow(tr("Label"), event_label_);

  event_kind_ = new QComboBox(ev_box);
  event_kind_->setObjectName(QStringLiteral("event_kind"));
  event_kind_->setToolTip(
      tr("Type of life event: Home purchase, Home sale (with optional IRC § 121 exclusion), Mortgage payoff, "
         "One-off expense, One-off inflow, Cash to brokerage transfer, or Gift (counts toward the estate tax "
         "exclusion over the annual exclusion)."));
  event_kind_->addItem(tr("Home purchase"), QStringLiteral("home_purchase"));
  event_kind_->addItem(tr("Home sale"), QStringLiteral("home_sale"));
  event_kind_->addItem(tr("Mortgage payoff"), QStringLiteral("mortgage_payoff"));
  event_kind_->addItem(tr("One-off expense"), QStringLiteral("one_off_expense"));
  event_kind_->addItem(tr("One-off inflow"), QStringLiteral("one_off_inflow"));
  event_kind_->addItem(tr("Cash to brokerage"), QStringLiteral("cash_to_brokerage"));
  event_kind_->addItem(tr("Gift"), QStringLiteral("gift"));
  ev_form->addRow(tr("Event type"), event_kind_);

  event_amount_ = new QLineEdit(ev_box);
  event_amount_->setObjectName(QStringLiteral("event_amount"));
  event_amount_->setPlaceholderText(tr("100000"));
  event_amount_->setToolTip(
      tr("Dollar amount for a one-off expense, one-off inflow, cash-to-brokerage transfer, or gift."));
  ev_form->addRow(tr("Amount"), event_amount_);

  event_donees_ = new QLineEdit(ev_box);
  event_donees_->setObjectName(QStringLiteral("event_donees"));
  event_donees_->setPlaceholderText(tr("1"));
  event_donees_->setToolTip(
      tr("Gift: how many people (not a spouse) it is shared equally among. Each gets the year's annual exclusion "
         "($19,000 in 2026) from each giver; the rest is a taxable gift (IRC 2503(b))."));
  ev_form->addRow(tr("Gift recipients"), event_donees_);

  event_donor_ = new QLineEdit(ev_box);
  event_donor_->setObjectName(QStringLiteral("event_donor"));
  event_donor_->setToolTip(
      tr("Gift: the name of the person giving it. Empty: a couple splits it, half from each (IRC 2513, with both "
         "consenting on Form 709); a one-person plan's person, or the survivor after a death."));
  ev_form->addRow(tr("Gift from"), event_donor_);

  event_dest_ = new QComboBox(ev_box);
  event_dest_->setObjectName(QStringLiteral("event_destination"));
  event_dest_->setToolTip(tr("Account receiving net proceeds from a home sale or one-off inflow: Cash or Brokerage (adds to cost basis)."));
  event_dest_->addItem(tr("Cash"), QStringLiteral("cash"));
  event_dest_->addItem(tr("Brokerage"), QStringLiteral("brokerage"));
  ev_form->addRow(tr("Proceeds destination"), event_dest_);

  event_purchase_price_ = new QLineEdit(ev_box);
  event_purchase_price_->setObjectName(QStringLiteral("event_purchase_price"));
  event_purchase_price_->setToolTip(tr("Total contract purchase price of the home in dollars."));
  ev_form->addRow(tr("Purchase price"), event_purchase_price_);

  event_down_payment_ = new QLineEdit(ev_box);
  event_down_payment_->setObjectName(QStringLiteral("event_down_payment"));
  event_down_payment_->setToolTip(tr("Cash down payment in dollars funded from accounts at purchase (leave empty for an all-cash purchase)."));
  ev_form->addRow(tr("Down payment"), event_down_payment_);

  event_closing_costs_ = new QLineEdit(ev_box);
  event_closing_costs_->setObjectName(QStringLiteral("event_closing_costs"));
  event_closing_costs_->setToolTip(tr("Buyer closing costs in dollars paid at purchase (default $0)."));
  ev_form->addRow(tr("Closing costs"), event_closing_costs_);

  event_new_mort_id_ = new QLineEdit(ev_box);
  event_new_mort_id_->setObjectName(QStringLiteral("event_new_mortgage_id"));
  event_new_mort_id_->setToolTip(tr("Optional unique ID for a new mortgage taken out with this home purchase."));
  ev_form->addRow(tr("New mortgage ID"), event_new_mort_id_);

  event_new_mort_principal_ = new QLineEdit(ev_box);
  event_new_mort_principal_->setObjectName(QStringLiteral("event_new_mortgage_principal"));
  event_new_mort_principal_->setToolTip(tr("Initial principal amount in dollars of the new mortgage (leave empty for all-cash purchase)."));
  ev_form->addRow(tr("New mortgage principal"), event_new_mort_principal_);

  event_new_mort_rate_ = new QLineEdit(ev_box);
  event_new_mort_rate_->setObjectName(QStringLiteral("event_new_mortgage_rate"));
  event_new_mort_rate_->setToolTip(tr("Fixed annual interest rate percentage for the new mortgage (e.g. 6.25 for 6.25%)."));
  ev_form->addRow(tr("New mortgage rate %"), event_new_mort_rate_);

  event_new_mort_term_ = new QLineEdit(ev_box);
  event_new_mort_term_->setObjectName(QStringLiteral("event_new_mortgage_term"));
  event_new_mort_term_->setPlaceholderText(tr("30"));
  event_new_mort_term_->setToolTip(tr("Amortization term in whole years for the new mortgage (e.g. 15 or 30)."));
  ev_form->addRow(tr("New mortgage term (yr)"), event_new_mort_term_);

  event_sale_price_ = new QLineEdit(ev_box);
  event_sale_price_->setObjectName(QStringLiteral("event_sale_price"));
  event_sale_price_->setToolTip(tr("Gross sale price of the home in dollars."));
  ev_form->addRow(tr("Sale price"), event_sale_price_);

  event_adjusted_basis_ = new QLineEdit(ev_box);
  event_adjusted_basis_->setObjectName(QStringLiteral("event_adjusted_basis"));
  event_adjusted_basis_->setToolTip(tr("Adjusted cost basis of the home in dollars (original purchase price plus capital improvements). Gain above basis may be taxed as long-term capital gain."));
  ev_form->addRow(tr("Adjusted basis"), event_adjusted_basis_);

  event_selling_costs_ = new QLineEdit(ev_box);
  event_selling_costs_->setObjectName(QStringLiteral("event_selling_costs"));
  event_selling_costs_->setToolTip(tr("Realtor commissions and seller closing costs in dollars (reduces both net proceeds and realized gain)."));
  ev_form->addRow(tr("Selling costs"), event_selling_costs_);

  event_primary_res_ = new QCheckBox(tr("Primary residence"), ev_box);
  event_primary_res_->setObjectName(QStringLiteral("event_primary_residence"));
  event_primary_res_->setToolTip(tr("Check if the home being sold was your primary residence (required for the IRC § 121 exclusion)."));
  event_primary_res_->setChecked(true);
  ev_form->addRow(QString(), event_primary_res_);

  event_sec121_ = new QCheckBox(tr("IRC 121 eligible (2 of last 5 years)"), ev_box);
  event_sec121_->setObjectName(QStringLiteral("event_section_121_eligible"));
  event_sec121_->setToolTip(
      tr("Check if you meet the IRC § 121 2-of-5-year ownership and use test to exclude up to $250,000 ($500,000 married filing jointly) of capital gain on the sale."));
  event_sec121_->setChecked(true);
  ev_form->addRow(QString(), event_sec121_);

  event_linked_mort_id_ = new QLineEdit(ev_box);
  event_linked_mort_id_->setObjectName(QStringLiteral("event_linked_mortgage_id"));
  event_linked_mort_id_->setToolTip(
      tr("Optional Mortgage ID to pay off automatically when this home sale or mortgage payoff event executes."));
  ev_form->addRow(tr("Linked mortgage ID"), event_linked_mort_id_);
  ev_v->addLayout(ev_form);

  auto* ev_btns = new QHBoxLayout();
  auto* ev_add = new QPushButton(tr("Add event"), ev_box);
  ev_add->setObjectName(QStringLiteral("life_event_add"));
  ev_add->setToolTip(tr("Add a new life event using the fields above."));
  event_update_ = new QPushButton(tr("Update selected"), ev_box);
  event_update_->setObjectName(QStringLiteral("life_event_update"));
  event_update_->setToolTip(tr("Replace the selected life event with the values currently entered above."));
  event_remove_ = new QPushButton(tr("Remove selected"), ev_box);
  event_remove_->setObjectName(QStringLiteral("life_event_remove"));
  event_remove_->setToolTip(tr("Remove the selected life event from the plan."));
  ev_btns->addWidget(ev_add);
  ev_btns->addWidget(event_update_);
  ev_btns->addWidget(event_remove_);
  ev_btns->addStretch(1);
  ev_v->addLayout(ev_btns);
  layout->addWidget(ev_box);

  connect(event_kind_, &QComboBox::currentIndexChanged, this, [this](int) { update_event_field_states(); });
  connect(event_list_, &QListWidget::currentRowChanged, this, [this](int row) {
    if (event_update_) event_update_->setEnabled(row >= 0);
    if (event_remove_) event_remove_->setEnabled(row >= 0);
    if (!text_ || row < 0 || !text_->value().contains("life_events") || !text_->value()["life_events"].is_array()) return;
    const auto& arr = text_->value()["life_events"];
    if (static_cast<std::size_t>(row) >= arr.size()) return;
    const auto& ev = arr[static_cast<std::size_t>(row)];
    const auto str_field = [&](const char* k) {
      return ev.contains(k) && ev[k].is_string() ? QString::fromStdString(ev[k].get<std::string>()) : QString();
    };
    event_year_->setText(QString::number(ev.value("year", 0)));
    event_label_->setText(str_field("label"));
    const QString kind = str_field("kind");
    const int ki = event_kind_->findData(kind);
    if (ki >= 0) event_kind_->setCurrentIndex(ki);
    event_amount_->setText(str_field("amount"));
    const int di = event_dest_->findData(str_field("destination").isEmpty() ? QStringLiteral("cash") : str_field("destination"));
    if (di >= 0) event_dest_->setCurrentIndex(di);
    event_purchase_price_->setText(str_field("purchase_price"));
    event_down_payment_->setText(str_field("down_payment"));
    event_closing_costs_->setText(str_field("closing_costs"));
    if (ev.contains("mortgage") && ev["mortgage"].is_object()) {
      const auto& m = ev["mortgage"];
      event_new_mort_id_->setText(QString::fromStdString(m.value("id", std::string())));
      event_new_mort_principal_->setText(m.contains("principal") && m["principal"].is_string()
                                             ? QString::fromStdString(m["principal"].get<std::string>())
                                             : QString());
      event_new_mort_rate_->setText(m.contains("annual_rate") && m["annual_rate"].is_string()
                                        ? rate_to_percent(QString::fromStdString(m["annual_rate"].get<std::string>()))
                                        : QString());
      event_new_mort_term_->setText(QString::number(m.value("term_years", 30)));
    } else {
      event_new_mort_id_->clear();
      event_new_mort_principal_->clear();
      event_new_mort_rate_->clear();
      event_new_mort_term_->clear();
    }
    event_sale_price_->setText(str_field("sale_price"));
    event_adjusted_basis_->setText(str_field("adjusted_basis"));
    event_selling_costs_->setText(str_field("selling_costs"));
    event_primary_res_->setChecked(ev.value("primary_residence", true));
    event_sec121_->setChecked(ev.value("section_121_eligible", true));
    event_linked_mort_id_->setText(str_field("mortgage_id"));
    event_donees_->setText(ev.contains("donees") && ev["donees"].is_number_integer()
                               ? QString::number(ev["donees"].get<int>())
                               : QString());
    event_donor_->setText(str_field("donor"));
    update_event_field_states();
  });
  connect(ev_add, &QPushButton::clicked, this, [this] {
    QString err;
    const auto entry = build_event_json_from_form(&err);
    if (!entry) {
      show_message(err, true);
      return;
    }
    add_life_event(*entry);
  });
  connect(event_update_, &QPushButton::clicked, this, [this] {
    if (!event_list_ || event_list_->currentRow() < 0) return;
    QString err;
    const auto entry = build_event_json_from_form(&err);
    if (!entry) {
      show_message(err, true);
      return;
    }
    update_life_event(event_list_->currentRow(), *entry);
  });
  connect(event_remove_, &QPushButton::clicked, this, [this] {
    if (event_list_) remove_life_event(event_list_->currentRow());
  });
  update_event_field_states();
}

void PlanEditor::update_event_field_states() {
  if (!event_kind_) return;
  const QString k = event_kind_->currentData().toString();
  const bool is_purchase = k == QStringLiteral("home_purchase");
  const bool is_sale = k == QStringLiteral("home_sale");
  const bool is_payoff = k == QStringLiteral("mortgage_payoff");
  const bool uses_amount =
      is_payoff || k == QStringLiteral("one_off_expense") || k == QStringLiteral("one_off_inflow") ||
      k == QStringLiteral("cash_to_brokerage") || k == QStringLiteral("gift");
  const bool is_gift = k == QStringLiteral("gift");
  const bool uses_dest = is_sale || k == QStringLiteral("one_off_inflow");
  if (event_amount_) event_amount_->setEnabled(uses_amount);
  if (event_dest_) event_dest_->setEnabled(uses_dest);
  if (event_purchase_price_) event_purchase_price_->setEnabled(is_purchase);
  if (event_down_payment_) event_down_payment_->setEnabled(is_purchase);
  if (event_closing_costs_) event_closing_costs_->setEnabled(is_purchase);
  if (event_new_mort_id_) event_new_mort_id_->setEnabled(is_purchase);
  if (event_new_mort_principal_) event_new_mort_principal_->setEnabled(is_purchase);
  if (event_new_mort_rate_) event_new_mort_rate_->setEnabled(is_purchase);
  if (event_new_mort_term_) event_new_mort_term_->setEnabled(is_purchase);
  if (event_sale_price_) event_sale_price_->setEnabled(is_sale);
  if (event_adjusted_basis_) event_adjusted_basis_->setEnabled(is_sale);
  if (event_selling_costs_) event_selling_costs_->setEnabled(is_sale);
  if (event_primary_res_) event_primary_res_->setEnabled(is_sale);
  if (event_sec121_) event_sec121_->setEnabled(is_sale);
  if (event_linked_mort_id_) event_linked_mort_id_->setEnabled(is_sale || is_payoff);
  if (event_donees_) event_donees_->setEnabled(is_gift);
  if (event_donor_) event_donor_->setEnabled(is_gift);
}

std::optional<nlohmann::json> PlanEditor::build_event_json_from_form(QString* error) const {
  bool ok = false;
  const int yr = event_year_ ? event_year_->text().trimmed().toInt(&ok) : 0;
  if (!ok || yr < 1900 || yr > 2200) {
    if (error) *error = tr("Event year must be a 4-digit year.");
    return std::nullopt;
  }
  const QString kind = event_kind_ ? event_kind_->currentData().toString() : QStringLiteral("one_off_expense");
  json entry = {{"year", yr}, {"kind", kind.toStdString()}};
  if (event_label_ && !event_label_->text().trimmed().isEmpty()) {
    entry["label"] = event_label_->text().trimmed().toStdString();
  }
  const auto add_money = [&](const char* key, QLineEdit* edit, const QString& label) -> bool {
    if (!edit || !edit->isEnabled() || edit->text().trimmed().isEmpty()) return true;
    QString err;
    const auto val = parse_typed_value(label, Kind::Money, true, edit->text().trimmed(), &err);
    if (!err.isEmpty()) {
      if (error) *error = err;
      return false;
    }
    if (val) entry[key] = *val;
    return true;
  };
  if (!add_money("amount", event_amount_, tr("Amount"))) return std::nullopt;
  if (event_dest_ && event_dest_->isEnabled()) {
    entry["destination"] = event_dest_->currentData().toString().toStdString();
  }
  if (!add_money("purchase_price", event_purchase_price_, tr("Purchase price"))) return std::nullopt;
  if (!add_money("down_payment", event_down_payment_, tr("Down payment"))) return std::nullopt;
  if (!add_money("closing_costs", event_closing_costs_, tr("Closing costs"))) return std::nullopt;
  if (event_new_mort_principal_ && event_new_mort_principal_->isEnabled() &&
      !event_new_mort_principal_->text().trimmed().isEmpty()) {
    QString err;
    const auto prin = parse_typed_value(tr("New mortgage principal"), Kind::Money, false,
                                        event_new_mort_principal_->text().trimmed(), &err);
    if (!err.isEmpty() || !prin) {
      if (error) *error = err;
      return std::nullopt;
    }
    const auto rate = parse_typed_value(tr("New mortgage rate %"), Kind::Rate, true,
                                        event_new_mort_rate_->text().trimmed(), &err);
    if (!err.isEmpty()) {
      if (error) *error = err;
      return std::nullopt;
    }
    bool term_ok = false;
    const int term = event_new_mort_term_->text().trimmed().isEmpty()
                         ? 30
                         : event_new_mort_term_->text().trimmed().toInt(&term_ok);
    if (!event_new_mort_term_->text().trimmed().isEmpty() && (!term_ok || term <= 0)) {
      if (error) *error = tr("New mortgage term must be a positive whole number of years.");
      return std::nullopt;
    }
    json m = {{"principal", *prin}, {"annual_rate", rate ? *rate : json("0")}, {"term_years", term}};
    if (event_new_mort_id_ && !event_new_mort_id_->text().trimmed().isEmpty()) {
      m["id"] = event_new_mort_id_->text().trimmed().toStdString();
    }
    entry["mortgage"] = std::move(m);
  }
  if (!add_money("sale_price", event_sale_price_, tr("Sale price"))) return std::nullopt;
  if (!add_money("adjusted_basis", event_adjusted_basis_, tr("Adjusted basis"))) return std::nullopt;
  if (!add_money("selling_costs", event_selling_costs_, tr("Selling costs"))) return std::nullopt;
  if (kind == QStringLiteral("home_sale")) {
    if (event_primary_res_) entry["primary_residence"] = event_primary_res_->isChecked();
    if (event_sec121_) entry["section_121_eligible"] = event_sec121_->isChecked();
  }
  if (event_linked_mort_id_ && event_linked_mort_id_->isEnabled() &&
      !event_linked_mort_id_->text().trimmed().isEmpty()) {
    entry["mortgage_id"] = event_linked_mort_id_->text().trimmed().toStdString();
  }
  if (event_donees_ && event_donees_->isEnabled() && !event_donees_->text().trimmed().isEmpty()) {
    bool donees_ok = false;
    const int donees = event_donees_->text().trimmed().toInt(&donees_ok);
    if (!donees_ok || donees < 1) {
      if (error) *error = tr("Gift recipients must be a whole number, at least 1.");
      return std::nullopt;
    }
    entry["donees"] = donees;
  }
  if (event_donor_ && event_donor_->isEnabled() && !event_donor_->text().trimmed().isEmpty()) {
    entry["donor"] = event_donor_->text().trimmed().toStdString();
  }
  return entry;
}

void PlanEditor::fill_mortgages() {
  if (!mortgage_list_) return;
  mortgage_list_->clear();
  if (!text_ || !text_->value().contains("mortgages") || !text_->value()["mortgages"].is_array()) {
    if (mortgage_remove_) mortgage_remove_->setEnabled(false);
    return;
  }
  for (const auto& m : text_->value()["mortgages"]) {
    if (!m.is_object()) continue;
    const QString id = QString::fromStdString(m.value("id", std::string("(unnamed)")));
    const QString prin = m.contains("principal") && m["principal"].is_string()
                             ? QString::fromStdString(m["principal"].get<std::string>())
                             : QStringLiteral("0");
    const QString rate = m.contains("annual_rate") && m["annual_rate"].is_string()
                             ? rate_to_percent(QString::fromStdString(m["annual_rate"].get<std::string>()))
                             : QStringLiteral("0");
    const int term = m.value("term_years", 30);
    mortgage_list_->addItem(tr("%1: $%2 @ %3% / %4 yr").arg(id, prin, rate).arg(term));
  }
  if (mortgage_remove_) mortgage_remove_->setEnabled(mortgage_list_->currentRow() >= 0);
}

void PlanEditor::fill_life_events() {
  if (!event_list_) return;
  event_list_->clear();
  if (!text_ || !text_->value().contains("life_events") || !text_->value()["life_events"].is_array()) {
    if (event_update_) event_update_->setEnabled(false);
    if (event_remove_) event_remove_->setEnabled(false);
    return;
  }
  for (const auto& ev : text_->value()["life_events"]) {
    if (!ev.is_object()) continue;
    const int yr = ev.value("year", 0);
    const QString kind = QString::fromStdString(ev.value("kind", std::string()));
    const QString label = QString::fromStdString(ev.value("label", std::string()));
    QString detail;
    if (ev.contains("sale_price") && ev["sale_price"].is_string()) {
      detail = QStringLiteral("$") + QString::fromStdString(ev["sale_price"].get<std::string>());
    } else if (ev.contains("purchase_price") && ev["purchase_price"].is_string()) {
      detail = QStringLiteral("$") + QString::fromStdString(ev["purchase_price"].get<std::string>());
    } else if (ev.contains("amount") && ev["amount"].is_string()) {
      detail = QStringLiteral("$") + QString::fromStdString(ev["amount"].get<std::string>());
    }
    QString text = QString::number(yr) + QStringLiteral(" — ") + kind;
    if (!label.isEmpty()) text += QStringLiteral(" (") + label + QStringLiteral(")");
    if (!detail.isEmpty()) text += QStringLiteral(": ") + detail;
    event_list_->addItem(text);
  }
  const bool has_sel = event_list_->currentRow() >= 0;
  if (event_update_) event_update_->setEnabled(has_sel);
  if (event_remove_) event_remove_->setEnabled(has_sel);
}

int PlanEditor::mortgage_count() const {
  if (!text_ || !text_->value().contains("mortgages") || !text_->value()["mortgages"].is_array()) return 0;
  return static_cast<int>(text_->value()["mortgages"].size());
}

bool PlanEditor::add_or_update_mortgage(const QString& id, const QString& principal, const QString& rate_pct,
                                        int term_years) {
  if (!text_) return false;
  QString err;
  const auto prin = parse_typed_value(tr("Principal"), Kind::Money, false, principal.trimmed(), &err);
  if (!err.isEmpty() || !prin) {
    show_message(err.isEmpty() ? tr("Principal is required.") : err, true);
    return false;
  }
  const auto rate = parse_typed_value(tr("Interest rate %"), Kind::Rate, true, rate_pct.trimmed(), &err);
  if (!err.isEmpty()) {
    show_message(err, true);
    return false;
  }
  json entry = {{"principal", *prin}, {"annual_rate", rate ? *rate : json("0")}, {"term_years", term_years}};
  const QString trimmed_id = id.trimmed();
  if (!trimmed_id.isEmpty()) entry["id"] = trimmed_id.toStdString();
  JsonText next = *text_;
  try {
    if (next.value().contains("mortgages") && next.value()["mortgages"].is_array()) {
      const auto& arr = next.value()["mortgages"];
      std::optional<std::size_t> found;
      if (!trimmed_id.isEmpty()) {
        for (std::size_t i = 0; i < arr.size(); ++i) {
          if (arr[i].is_object() && arr[i].value("id", std::string()) == trimmed_id.toStdString()) {
            found = i;
            break;
          }
        }
      }
      if (found) {
        next.set({std::string("mortgages"), *found}, entry);
      } else {
        next.set({std::string("mortgages"), arr.size()}, entry);
      }
    } else {
      next.set({std::string("mortgages")}, json::array({entry}));
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Saved mortgage."));
}

bool PlanEditor::remove_mortgage(int index) {
  if (!text_ || index < 0 || !text_->value().contains("mortgages") || !text_->value()["mortgages"].is_array()) {
    return false;
  }
  const auto& arr = text_->value()["mortgages"];
  if (static_cast<std::size_t>(index) >= arr.size()) return false;
  JsonText next = *text_;
  try {
    next.remove({std::string("mortgages"), static_cast<std::size_t>(index)});
    const json* after = next.find({std::string("mortgages")});
    if (after && after->is_array() && after->empty()) next.remove({std::string("mortgages")});
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Removed mortgage."));
}

int PlanEditor::life_event_count() const {
  if (!text_ || !text_->value().contains("life_events") || !text_->value()["life_events"].is_array()) return 0;
  return static_cast<int>(text_->value()["life_events"].size());
}

bool PlanEditor::add_life_event(const nlohmann::json& entry) {
  if (!text_) return false;
  JsonText next = *text_;
  try {
    if (next.value().contains("life_events") && next.value()["life_events"].is_array()) {
      const auto n = next.value()["life_events"].size();
      next.set({std::string("life_events"), n}, entry);
    } else {
      next.set({std::string("life_events")}, json::array({entry}));
    }
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Added life event."));
}

bool PlanEditor::update_life_event(int index, const nlohmann::json& entry) {
  if (!text_ || index < 0 || !text_->value().contains("life_events") || !text_->value()["life_events"].is_array()) {
    return false;
  }
  const auto& arr = text_->value()["life_events"];
  if (static_cast<std::size_t>(index) >= arr.size()) return false;
  JsonText next = *text_;
  try {
    next.set({std::string("life_events"), static_cast<std::size_t>(index)}, entry);
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Updated life event."));
}

bool PlanEditor::remove_life_event(int index) {
  if (!text_ || index < 0 || !text_->value().contains("life_events") || !text_->value()["life_events"].is_array()) {
    return false;
  }
  const auto& arr = text_->value()["life_events"];
  if (static_cast<std::size_t>(index) >= arr.size()) return false;
  JsonText next = *text_;
  try {
    next.remove({std::string("life_events"), static_cast<std::size_t>(index)});
    const json* after = next.find({std::string("life_events")});
    if (after && after->is_array() && after->empty()) next.remove({std::string("life_events")});
  } catch (const std::exception& e) {
    show_message(tr("Not saved: %1").arg(QString::fromUtf8(e.what())), true);
    return false;
  }
  return commit_doc(std::move(next), tr("Removed life event."));
}

}  // namespace retiretier::app
