#include "plan_needs.hpp"

#include <QStringList>

#include <algorithm>
#include <exception>
#include <string>

#include "retiretier/decimal.hpp"

namespace retiretier::app {

using nlohmann::json;

namespace {

const json* at(const json& object, const char* key) {
  if (!object.is_object()) return nullptr;
  const auto it = object.find(key);
  return it == object.end() || it->is_null() ? nullptr : &*it;
}

bool has(const json& object, const char* key) { return at(object, key) != nullptr; }

bool has_items(const json& object, const char* key) {
  const json* v = at(object, key);
  return v && (v->is_object() || v->is_array()) && !v->empty();
}

// Given and not zero. Amounts by year count when there are any.
bool nonzero(const json& object, const char* key) {
  const json* v = at(object, key);
  if (!v) return false;
  if (v->is_object()) return !v->empty();
  try {
    return !Decimal::parse(v->is_string() ? v->get<std::string>() : v->dump()).is_zero();
  } catch (const std::exception&) {
    return true;
  }
}

bool is(const json& object, const char* key, const char* value) {
  const json* v = at(object, key);
  return v && v->is_string() && v->get<std::string>() == value;
}

class Needs {
 public:
  void add(const QString& key, const QString& cause, bool met, bool clear = false) {
    const bool known = std::any_of(list.begin(), list.end(), [&](const PlanNeed& n) { return n.key == key; });
    if (!known) list.push_back({key, cause, clear, met});
  }
  std::vector<PlanNeed> list;
};

void person_needs(Needs& needs, const json& plan, const json& people, std::size_t i) {
  const json& p = people[i];
  const QString me = QStringLiteral("people/%1/").arg(i);
  const auto need = [&](const char* key, const char* cause, bool met) {
    needs.add(me + QLatin1String(key), me + QLatin1String(cause), met);
  };

  const bool pia = has(p, "social_security_pia");
  if (pia) {
    need("social_security_claim_age", "social_security_pia", has(p, "social_security_claim_age"));
    for (const char* old : {"social_security_annual", "social_security_start_year"}) {
      const bool set = old == std::string("social_security_annual") ? nonzero(p, old) : has(p, old);
      if (set) needs.add(me + QLatin1String(old), me + QStringLiteral("social_security_pia"), false, true);
    }
  } else if (has(p, "social_security_claim_age")) {
    need("social_security_pia", "social_security_claim_age", false);
  }
  if (const json* late = at(p, "late_spouse"); late && late->is_object() && !late->empty()) {
    const std::string cause = "late_spouse/" + late->begin().key();
    for (const char* key : {"birth_date", "death_date", "social_security_pia"}) {
      needs.add(me + QStringLiteral("late_spouse/") + QLatin1String(key), me + QString::fromStdString(cause),
                has(*late, key));
    }
    need("social_security_pia", cause.c_str(), pia);
    need("social_security_claim_age", cause.c_str(), has(p, "social_security_claim_age"));
  } else if (people.size() == 1 && has(p, "survivor_benefit_age")) {
    for (const char* key : {"birth_date", "death_date", "social_security_pia"}) {
      needs.add(me + QStringLiteral("late_spouse/") + QLatin1String(key), me + QStringLiteral("survivor_benefit_age"),
                false);
    }
  }
  if (nonzero(p, "social_security_annual") && !pia) {
    need("social_security_start_year", "social_security_annual", has(p, "social_security_start_year"));
  }
  // Spouse's and survivor benefits need both people's PIA.
  if (people.size() == 2 && (pia || has(p, "social_security_claim_age"))) {
    const json& other = people[1 - i];
    const QString them = QStringLiteral("people/%1/").arg(1 - i);
    needs.add(them + QStringLiteral("social_security_pia"), me + QStringLiteral("social_security_pia"),
              has(other, "social_security_pia"));
    needs.add(them + QStringLiteral("social_security_claim_age"), me + QStringLiteral("social_security_pia"),
              has(other, "social_security_claim_age"));
  }

  if (has(p, "marketplace_benchmark_premium")) {
    needs.add(QStringLiteral("health_premium_growth"), me + QStringLiteral("marketplace_benchmark_premium"),
              has(plan, "health_premium_growth"));
  } else {
    for (const char* cause : {"marketplace_premium", "marketplace_from"}) {
      if (has(p, cause)) need("marketplace_benchmark_premium", cause, false);
    }
  }

  if (has(p, "medicare_start_month")) {
    need("medicare_start_year", "medicare_start_month", has(p, "medicare_start_year"));
  }
  if (const json* defer = at(p, "defer_medicare_until_retirement"); defer && defer->is_boolean() && defer->get<bool>()) {
    need("retirement_date", "defer_medicare_until_retirement", has(p, "retirement_date"));
  }
  for (const char* cause : {"traditional_contribution", "roth_contribution"}) {
    if (nonzero(p, cause)) need("wages", cause, has(p, "wages"));
  }

  if (const json* sepp = at(p, "sepp")) {
    for (const char* cause : {"method", "annual_amount", "initial_balance", "interest_rate"}) {
      if (has(*sepp, cause)) {
        needs.add(me + QStringLiteral("sepp/start_year"), me + QStringLiteral("sepp/") + QLatin1String(cause),
                  has(*sepp, "start_year"));
      }
    }
    if (is(*sepp, "method", "fixed")) {
      need("sepp/annual_amount", "sepp/method", nonzero(*sepp, "annual_amount"));
    }
  }

  if (has(p, "death_date")) {
    if (const json* b = at(plan, "brokerage"); b && nonzero(*b, "balance")) {
      needs.add(QStringLiteral("brokerage/step_up_at_death"), me + QStringLiteral("death_date"),
                has(*b, "step_up_at_death"));
    }
  }
}

}  // namespace

std::vector<PlanNeed> plan_needs(const json& plan) {
  Needs needs;
  if (const json* c = at(plan, "conversions"); c && is(*c, "strategy", "fill_bracket")) {
    needs.add(QStringLiteral("conversions/fill_rate"), QStringLiteral("conversions/strategy"),
              nonzero(*c, "fill_rate"));
  }

  const auto spending = [&](const QString& cause) { needs.add(QStringLiteral("spending"), cause, has(plan, "spending")); };
  for (const char* key : {"cash_balance", "cash_return", "spending_growth"}) {
    if (nonzero(plan, key)) spending(QLatin1String(key));
  }
  for (const char* key : {"spending_guardrails", "withdrawal_limits", "brokerage"}) {
    if (has_items(plan, key)) {
      spending(QLatin1String(key) + QLatin1Char('/') + QString::fromStdString(at(plan, key)->begin().key()));
    }
  }
  for (const char* key : {"cash_buckets", "brokerage_buckets", "mortgages", "life_events"}) {
    if (has_items(plan, key)) spending(QLatin1String(key));
  }

  if (const json* people = at(plan, "people"); people && people->is_array()) {
    for (std::size_t i = 0; i < people->size(); ++i) person_needs(needs, plan, *people, i);
  }

  if (const json* r = at(plan, "recurring_income")) {
    const auto part_of = [&](const char* part, const char* whole) {
      if (nonzero(*r, part)) {
        needs.add(QStringLiteral("recurring_income/") + QLatin1String(whole),
                  QStringLiteral("recurring_income/") + QLatin1String(part), has(*r, whole));
      }
    };
    part_of("us_government_interest", "taxable_interest");
    part_of("tax_exempt_interest_wi_exempt", "tax_exempt_interest");
    part_of("qualified_dividends", "ordinary_dividends");
  }

  if (const json* w = at(plan, "wisconsin_credits"); w && nonzero(*w, "rent")) {
    needs.add(QStringLiteral("wisconsin_credits/rent_includes_heat"), QStringLiteral("wisconsin_credits/rent"),
              has(*w, "rent_includes_heat"));
  }
  return needs.list;
}

bool in_plan_needs(const QString& key) {
  static const QStringList exact{
      QStringLiteral("spending"),        QStringLiteral("cash_balance"),
      QStringLiteral("cash_return"),     QStringLiteral("spending_growth"),
      QStringLiteral("health_premium_growth"),
      QStringLiteral("conversions/strategy"), QStringLiteral("conversions/fill_rate"),
      QStringLiteral("recurring_income/us_government_interest"), QStringLiteral("recurring_income/taxable_interest"),
      QStringLiteral("recurring_income/tax_exempt_interest_wi_exempt"),
      QStringLiteral("recurring_income/tax_exempt_interest"),
      QStringLiteral("recurring_income/qualified_dividends"), QStringLiteral("recurring_income/ordinary_dividends"),
      QStringLiteral("wisconsin_credits/rent"), QStringLiteral("wisconsin_credits/rent_includes_heat")};
  static const QStringList person{
      QStringLiteral("social_security_pia"),    QStringLiteral("social_security_claim_age"),
      QStringLiteral("social_security_annual"), QStringLiteral("social_security_start_year"),
      QStringLiteral("marketplace_benchmark_premium"), QStringLiteral("marketplace_premium"),
      QStringLiteral("marketplace_from"),       QStringLiteral("medicare_start_month"),
      QStringLiteral("medicare_start_year"),    QStringLiteral("defer_medicare_until_retirement"),
      QStringLiteral("retirement_date"),        QStringLiteral("traditional_contribution"),
      QStringLiteral("roth_contribution"),      QStringLiteral("wages"),
      QStringLiteral("death_date")};
  if (exact.contains(key)) return true;
  if (key.startsWith(QStringLiteral("brokerage/")) || key.startsWith(QStringLiteral("spending_guardrails/")) ||
      key.startsWith(QStringLiteral("withdrawal_limits/"))) {
    return true;
  }
  if (!key.startsWith(QStringLiteral("people/"))) return false;
  const QString field = key.section(QLatin1Char('/'), 2);
  return person.contains(field) || field.startsWith(QStringLiteral("sepp/")) ||
         field.startsWith(QStringLiteral("late_spouse/")) || field == QLatin1String("survivor_benefit_age");
}

}  // namespace retiretier::app
