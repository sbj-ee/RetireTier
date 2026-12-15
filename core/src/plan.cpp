#include "tierline/plan.hpp"

#include <stdexcept>
#include <string>

#include "tierline/federal_tax.hpp"

namespace tierline {
namespace {

Rules view(const RuleSet& set, Trace* trace) { return trace ? Rules{set, *trace} : Rules::untraced(set); }

std::string rules_label(const RuleSet& set) {
  if (set.projected_from()) return "projected from " + std::to_string(*set.projected_from());
  return set.status();
}

Money grow(Money m, const Decimal& rate) { return m + multiply(m, rate); }

void require_non_negative(const std::string& name, Money m) {
  if (m < Money{}) throw std::invalid_argument(name + " must not be negative");
}

// Largest whole-dollar amount in [0, upper] for which fits(amount) holds,
// given fits is monotone (true, then false). Returns 0 if even 0 does not
// fit.
template <typename Fits>
Money largest_fitting(Money upper, Fits fits) {
  std::int64_t lo = 0;
  std::int64_t hi = upper.cents() / 100;
  if (!fits(Money{})) return Money{};
  if (fits(upper)) return upper;
  while (lo < hi) {  // fits(lo) holds; answer in [lo, hi]
    const std::int64_t mid = lo + (hi - lo + 1) / 2;
    if (fits(Money::dollars(mid))) {
      lo = mid;
    } else {
      hi = mid - 1;
    }
  }
  return Money::dollars(lo);
}

// Top of the federal bracket taxed at `rate` for this status; nullopt for
// the top bracket.
std::optional<Money> bracket_top(Rules rules, FilingStatus status, const Decimal& rate) {
  const Schedule s = schedule_from_rule(rules, bracket_rule_id(rules, status));
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (s[i].rate == rate) {
      if (i + 1 == s.size()) return std::nullopt;
      return s[i + 1].start;
    }
  }
  throw std::invalid_argument("conversions.fill_rate " + rate.to_string() + " is not a " +
                              std::to_string(rules.tax_year()) + " federal bracket rate");
}

// Highest MAGI that stays within IRMAA tier `tier` (table rows are
// inclusive maxima). nullopt when the tier has no ceiling.
std::optional<Money> irmaa_tier_ceiling(Rules rules, const Filing& filing, int tier) {
  const auto& rows = rules.table("irmaa.partb.tiers." + threshold_column(filing));
  for (const auto& row : rows) {
    if (row.at("tier").get<int>() != tier) continue;
    if (!row.contains("magi_max") || row.at("magi_max").is_null()) return std::nullopt;
    Money max = Money::parse(row.at("magi_max").get<std::string>());
    if (!row.value("max_inclusive", true)) max -= Money::from_cents(1);
    return max;
  }
  throw std::invalid_argument("conversions.max_irmaa_tier " + std::to_string(tier) + " is not an IRMAA tier");
}

int age_by_dec_31(const Date& birth, int year) { return year - birth.year; }

}  // namespace

void validate_plan(const Plan& p) {
  if (p.start_year <= 0 || p.end_year < p.start_year) throw std::invalid_argument("plan years: end_year before start_year");
  if (p.end_year - p.start_year > 100) throw std::invalid_argument("plan years: more than 100 years");
  const bool joint = p.filing.status == FilingStatus::MarriedJoint;
  if (p.people.size() != (joint ? 2u : 1u)) {
    throw std::invalid_argument(joint ? "a joint plan needs two people" : "a plan not filed jointly has one person");
  }
  for (const auto& person : p.people) {
    require_non_negative(person.name + ".traditional_balance", person.traditional_balance);
    require_non_negative(person.name + ".roth_balance", person.roth_balance);
    require_non_negative(person.name + ".social_security_annual", person.social_security_annual);
    for (const auto& [y, m] : person.planned_withdrawals) require_non_negative(person.name + ".planned_withdrawals", m);
    if (person.social_security_annual > Money{} && !person.social_security_start_year) {
      throw std::invalid_argument(person.name + ": social_security_start_year is required with a benefit");
    }
  }
  const auto& r = p.recurring;
  if (r.ira_distributions != Money{} || r.qualified_charitable_distributions != Money{} ||
      r.roth_conversions != Money{} || r.social_security_benefits != Money{}) {
    throw std::invalid_argument(
        "recurring income must not include IRA distributions, QCDs, Roth conversions or Social Security: the plan "
        "computes those");
  }
  if (p.state && *p.state != "us-wi") throw std::invalid_argument("state: only us-wi is supported");
  const auto& c = p.conversions;
  if (c.kind == ConversionStrategy::Kind::FillBracket && c.fill_rate.is_zero()) {
    throw std::invalid_argument("conversions.fill_rate is required");
  }
  for (const auto& [y, m] : c.fixed_by_year) require_non_negative("conversions.fixed_by_year", m);
  if (c.max_irmaa_tier && *c.max_irmaa_tier < 0) throw std::invalid_argument("conversions.max_irmaa_tier < 0");
}

PlanResult run_plan(const Plan& plan, const std::filesystem::path& rules_dir, Trace* trace) {
  validate_plan(plan);
  PlanResult result;
  std::vector<Money> traditional, roth, ss;
  for (const auto& p : plan.people) {
    traditional.push_back(p.traditional_balance);
    roth.push_back(p.roth_balance);
    ss.push_back(p.social_security_annual);
  }
  std::map<int, MagiRecord> magi = plan.magi_history;

  for (int year = plan.start_year; year <= plan.end_year; ++year) {
    PlanYear out;
    out.year = year;
    const RuleSet fed_set = resolve_rules(rules_dir, "us-federal", year, plan.rules_growth);
    const Rules fed = view(fed_set, trace);
    out.federal_rules = rules_label(fed_set);
    result.any_projected_rules = result.any_projected_rules || fed_set.projected_from().has_value();

    // Social Security: COLA from the second plan year on.
    Decimal cola = plan.ss_cola;
    if (year > plan.start_year) {
      if (fed_set.has("ss.cola")) {
        cola = fed.decimal("ss.cola");
        out.ss_cola_published = true;
      }
      for (auto& s : ss) s = grow(s, cola);
    }

    HouseholdYear h;
    h.tax_year = year;
    h.filing = plan.filing;
    h.primary = Filer{plan.people[0].birth, plan.people[0].blind};
    if (plan.people.size() == 2) h.spouse = Filer{plan.people[1].birth, plan.people[1].blind};
    h.income = plan.recurring;

    // RMDs, withdrawals, Social Security.
    for (std::size_t i = 0; i < plan.people.size(); ++i) {
      const PlanPerson& person = plan.people[i];
      PlanPersonYear py;
      py.name = person.name;
      py.age = age_by_dec_31(person.birth, year);
      py.traditional_start = traditional[i];
      py.roth_start = roth[i];
      std::optional<ApplicableAge> applicable = rmd_applicable_age(fed, person.birth);
      if (!applicable) applicable = person.rmd_applicable_age;
      if (!applicable) {
        throw std::invalid_argument(person.name +
                                    ": the rules leave the RMD applicable age unresolved for this birth date; set "
                                    "rmd_applicable_age (73 or 75)");
      }
      if (year >= first_rmd_year(person.birth, *applicable) && traditional[i] > Money{}) {
        py.rmd = min(rmd_amount(traditional[i], uniform_lifetime_divisor(fed, py.age)), traditional[i]);
      }
      Money planned;
      if (auto it = person.planned_withdrawals.find(year); it != person.planned_withdrawals.end()) planned = it->second;
      py.withdrawal = min(max(py.rmd, planned), traditional[i]);
      if (person.social_security_start_year && year >= *person.social_security_start_year) py.social_security = ss[i];
      h.income.ira_distributions += py.withdrawal;
      h.income.social_security_benefits += py.social_security;
      out.people.push_back(py);
    }

    // Roth conversion.
    Money available;
    for (std::size_t i = 0; i < plan.people.size(); ++i) available += traditional[i] - out.people[i].withdrawal;
    const auto& c = plan.conversions;
    const bool in_window =
        (!c.first_year || year >= *c.first_year) && (!c.last_year || year <= *c.last_year);
    Money conversion;
    if (in_window && c.kind == ConversionStrategy::Kind::Fixed) {
      if (auto it = c.fixed_by_year.find(year); it != c.fixed_by_year.end()) conversion = min(it->second, available);
    } else if (in_window && c.kind == ConversionStrategy::Kind::FillBracket) {
      const std::optional<Money> top = bracket_top(fed, plan.filing.status, c.fill_rate);
      out.conversion_limit_rate = c.fill_rate;
      std::optional<RuleSet> premium_set;
      if (c.max_irmaa_tier) {
        const int lookback = static_cast<int>(fed.integer("irmaa.lookback_years"));
        premium_set = resolve_rules(rules_dir, "us-federal", year + lookback, plan.rules_growth);
        out.irmaa_magi_cap = irmaa_tier_ceiling(view(*premium_set, trace), plan.filing, *c.max_irmaa_tier);
      }
      const auto fits = [&](Money amount) {
        HouseholdYear trial = h;
        trial.income.roth_conversions = amount;
        const HouseholdTax t = federal_household_tax(Rules::untraced(fed_set), trial);
        if (top && t.taxable_income > *top) return false;
        if (out.irmaa_magi_cap && t.irmaa_magi > *out.irmaa_magi_cap) return false;
        return true;
      };
      conversion = largest_fitting(available, fits);
      if (conversion == available) {
        out.conversion_stopped_by = "balance";
      } else {
        HouseholdYear trial = h;
        trial.income.roth_conversions = conversion + Money::dollars(1);
        const HouseholdTax t = federal_household_tax(Rules::untraced(fed_set), trial);
        out.conversion_stopped_by = top && t.taxable_income > *top ? "bracket" : "irmaa";
      }
    }
    h.income.roth_conversions = conversion;
    Money left = conversion;
    for (std::size_t i = 0; i < plan.people.size(); ++i) {
      const Money from_this = min(left, traditional[i] - out.people[i].withdrawal);
      out.people[i].conversion = from_this;
      left -= from_this;
    }

    // Taxes.
    out.household = h;
    out.federal = federal_household_tax(fed, h);
    if (plan.state) {
      const RuleSet state_set = resolve_rules(rules_dir, *plan.state, year, plan.rules_growth);
      out.state_rules = rules_label(state_set);
      result.any_projected_rules = result.any_projected_rules || state_set.projected_from().has_value();
      out.state = wisconsin_household_tax(view(state_set, trace), h, out.federal, plan.wisconsin);
    }
    magi[year] = out.federal.irmaa_record();

    // IRMAA for this premium year.
    for (std::size_t i = 0; i < plan.people.size(); ++i) {
      auto& py = out.people[i];
      py.irmaa = irmaa_for_person(fed, Person{py.name, plan.people[i].birth}, year, magi);
      if (py.irmaa.computed()) {
        out.irmaa_surcharge += py.irmaa.year().annual_addon;
      } else if (py.irmaa.on_medicare()) {
        out.irmaa_unknown = true;
      }
    }

    // Balances.
    for (std::size_t i = 0; i < plan.people.size(); ++i) {
      auto& py = out.people[i];
      traditional[i] = grow(traditional[i] - py.withdrawal - py.conversion, plan.investment_return);
      roth[i] = grow(roth[i] + py.conversion, plan.investment_return);
      py.traditional_end = traditional[i];
      py.roth_end = roth[i];
    }

    const Money state_tax = out.state ? out.state->tax : Money{};
    out.total_tax = out.federal.federal_income_tax + state_tax + out.irmaa_surcharge;
    result.total_federal += out.federal.federal_income_tax;
    result.total_state += state_tax;
    result.total_irmaa += out.irmaa_surcharge;
    result.total += out.total_tax;
    result.irmaa_unknown = result.irmaa_unknown || out.irmaa_unknown;
    result.years.push_back(std::move(out));
  }
  for (std::size_t i = 0; i < plan.people.size(); ++i) {
    result.ending_traditional += traditional[i];
    result.ending_roth += roth[i];
  }
  return result;
}

// ---- JSON -----------------------------------------------------------------

namespace {

using nlohmann::json;

Money money_field(const json& j, const std::string& key, const std::string& where) {
  if (!j.contains(key)) return Money{};
  const auto& v = j.at(key);
  if (!v.is_string()) throw std::invalid_argument(where + key + ": amounts are strings, e.g. \"1234.56\"");
  try {
    return Money::parse(v.get<std::string>());
  } catch (const std::exception& e) {
    throw std::invalid_argument(where + key + ": " + e.what());
  }
}

Decimal rate_field(const json& j, const std::string& key, const std::string& where) {
  if (!j.contains(key)) return Decimal{};
  const auto& v = j.at(key);
  if (!v.is_string()) throw std::invalid_argument(where + key + ": rates are strings, e.g. \"0.05\"");
  try {
    return Decimal::parse(v.get<std::string>());
  } catch (const std::exception& e) {
    throw std::invalid_argument(where + key + ": " + e.what());
  }
}

std::map<int, Money> by_year(const json& j, const std::string& key, const std::string& where) {
  std::map<int, Money> out;
  if (!j.contains(key)) return out;
  for (const auto& [y, v] : j.at(key).items()) {
    int year = 0;
    try {
      year = std::stoi(y);
    } catch (const std::exception&) {
      throw std::invalid_argument(where + key + ": \"" + y + "\" is not a year");
    }
    out[year] = money_field(j.at(key), y, where + key + ".");
  }
  return out;
}

void check_keys(const json& j, std::initializer_list<const char*> allowed, const std::string& where) {
  if (!j.is_object()) throw std::invalid_argument(where + ": expected an object");
  for (const auto& [k, v] : j.items()) {
    bool ok = false;
    for (const char* a : allowed) ok = ok || k == a;
    if (!ok) throw std::invalid_argument(where + ": unknown field \"" + k + "\"");
  }
}

}  // namespace

Plan plan_from_json(const json& doc) {
  check_keys(doc,
             {"description", "start_year", "end_year", "filing_status", "lived_with_spouse", "people", "recurring_income",
              "state", "wisconsin_exclude_conversions", "conversions", "magi_history", "investment_return", "ss_cola",
              "rules_growth"},
             "plan");
  Plan p;
  p.start_year = doc.at("start_year").get<int>();
  p.end_year = doc.at("end_year").get<int>();
  p.filing = Filing{parse_filing_status(doc.at("filing_status").get<std::string>()),
                    doc.value("lived_with_spouse", false)};
  for (const auto& j : doc.at("people")) {
    check_keys(j,
               {"name", "birth_date", "blind", "traditional_balance", "roth_balance", "social_security_annual",
                "social_security_start_year", "planned_withdrawals", "rmd_applicable_age"},
               "people[]");
    PlanPerson person;
    person.name = j.value("name", p.people.empty() ? std::string("primary") : std::string("spouse"));
    const std::string where = person.name + ".";
    person.birth = Date::parse(j.at("birth_date").get<std::string>());
    person.blind = j.value("blind", false);
    person.traditional_balance = money_field(j, "traditional_balance", where);
    person.roth_balance = money_field(j, "roth_balance", where);
    person.social_security_annual = money_field(j, "social_security_annual", where);
    if (j.contains("social_security_start_year")) person.social_security_start_year = j.at("social_security_start_year").get<int>();
    person.planned_withdrawals = by_year(j, "planned_withdrawals", where);
    if (j.contains("rmd_applicable_age")) person.rmd_applicable_age = ApplicableAge{j.at("rmd_applicable_age").get<int>(), 0};
    p.people.push_back(person);
  }
  if (doc.contains("recurring_income")) {
    const auto& r = doc.at("recurring_income");
    check_keys(r,
               {"wages", "taxable_interest", "us_government_interest", "tax_exempt_interest",
                "tax_exempt_interest_wi_exempt", "pensions_annuities", "other_ordinary_income", "adjustments"},
               "recurring_income");
    const std::string w = "recurring_income.";
    p.recurring.wages = money_field(r, "wages", w);
    p.recurring.taxable_interest = money_field(r, "taxable_interest", w);
    p.recurring.us_government_interest = money_field(r, "us_government_interest", w);
    p.recurring.tax_exempt_interest = money_field(r, "tax_exempt_interest", w);
    p.recurring.tax_exempt_interest_wi_exempt = money_field(r, "tax_exempt_interest_wi_exempt", w);
    p.recurring.pensions_annuities = money_field(r, "pensions_annuities", w);
    p.recurring.other_ordinary_income = money_field(r, "other_ordinary_income", w);
    p.recurring.adjustments = money_field(r, "adjustments", w);
  }
  if (doc.contains("state") && !doc.at("state").is_null()) p.state = doc.at("state").get<std::string>();
  p.wisconsin.roth_conversions_qualify_for_retirement_subtraction = !doc.value("wisconsin_exclude_conversions", false);
  if (doc.contains("conversions")) {
    const auto& c = doc.at("conversions");
    check_keys(c, {"strategy", "amounts", "fill_rate", "max_irmaa_tier", "first_year", "last_year"}, "conversions");
    const std::string kind = c.value("strategy", "none");
    if (kind == "none") {
      p.conversions.kind = ConversionStrategy::Kind::None;
    } else if (kind == "fixed") {
      p.conversions.kind = ConversionStrategy::Kind::Fixed;
    } else if (kind == "fill_bracket") {
      p.conversions.kind = ConversionStrategy::Kind::FillBracket;
    } else {
      throw std::invalid_argument("conversions.strategy: \"" + kind + "\" (expected none, fixed or fill_bracket)");
    }
    p.conversions.fixed_by_year = by_year(c, "amounts", "conversions.");
    p.conversions.fill_rate = rate_field(c, "fill_rate", "conversions.");
    if (c.contains("max_irmaa_tier")) p.conversions.max_irmaa_tier = c.at("max_irmaa_tier").get<int>();
    if (c.contains("first_year")) p.conversions.first_year = c.at("first_year").get<int>();
    if (c.contains("last_year")) p.conversions.last_year = c.at("last_year").get<int>();
  }
  if (doc.contains("magi_history")) {
    for (const auto& [y, v] : doc.at("magi_history").items()) {
      check_keys(v, {"magi", "filing_status", "lived_with_spouse"}, "magi_history." + y);
      p.magi_history[std::stoi(y)] =
          MagiRecord{money_field(v, "magi", "magi_history." + y + "."),
                     Filing{parse_filing_status(v.at("filing_status").get<std::string>()),
                            v.value("lived_with_spouse", false)}};
    }
  }
  p.investment_return = rate_field(doc, "investment_return", "");
  p.ss_cola = rate_field(doc, "ss_cola", "");
  if (doc.contains("rules_growth")) {
    const auto& g = doc.at("rules_growth");
    check_keys(g, {"cpi_u", "chained_cpi_u", "part_b_premium", "awi"}, "rules_growth");
    p.rules_growth.cpi_u = rate_field(g, "cpi_u", "rules_growth.");
    p.rules_growth.chained_cpi_u = rate_field(g, "chained_cpi_u", "rules_growth.");
    p.rules_growth.part_b_premium = rate_field(g, "part_b_premium", "rules_growth.");
    p.rules_growth.awi = rate_field(g, "awi", "rules_growth.");
  }
  validate_plan(p);
  return p;
}

}  // namespace tierline
