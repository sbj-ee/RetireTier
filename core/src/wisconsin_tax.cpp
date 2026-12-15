#include "retiretier/wisconsin_tax.hpp"

#include <stdexcept>
#include <string>

#include "retiretier/decimal.hpp"
#include "retiretier/federal_tax.hpp"

namespace retiretier {
namespace {

Money money_at(const nlohmann::json& row, const char* key) { return Money::parse(row.at(key).get<std::string>()); }

// Age attained on the birthday: at least `age` by December 31 of `year`.
bool at_least_age_by_dec_31(const Date& birth, std::int64_t age, int year) {
  return birth.year + age <= year;
}

std::string wi_status_key(FilingStatus s) {
  if (s == FilingStatus::QualifyingSurvivingSpouse) {
    throw RulesError("Wisconsin has no qualifying surviving spouse status; file as single or head of household");
  }
  return status_key(s);
}

Money clamp_zero(Money m) { return m < Money{} ? Money{} : m; }

}  // namespace

Money wisconsin_standard_deduction(Rules rules, FilingStatus status, Money income) {
  const auto& table = rules.table("wi.standard_deduction." + wi_status_key(status));
  if (!table.is_array() || table.empty()) throw RulesError("wi.standard_deduction table is empty");
  // The row whose "over" the income exceeds (the first row covers 0 and below).
  const nlohmann::json* row = &table.at(0);
  for (const auto& r : table) {
    if (money_at(r, "over") < income) row = &r;
  }
  const Money base = money_at(*row, "base");
  const Decimal rate = Decimal::parse(row->at("rate").get<std::string>());
  const Money excess = clamp_zero(income - money_at(*row, "minus_over"));
  const Money amount = clamp_zero(base - multiply(excess, rate));
  return amount < base ? amount : base;
}

WisconsinTax wisconsin_household_tax(Rules rules, const HouseholdYear& h, const HouseholdTax& federal,
                                     const WisconsinOptions& options) {
  if (rules.jurisdiction() != "us-wi") {
    throw RulesError("wisconsin_household_tax needs us-wi rules, not " + rules.jurisdiction());
  }
  if (rules.tax_year() != h.tax_year) {
    throw RulesError("Wisconsin rules are for " + std::to_string(rules.tax_year()) + " but the household year is " +
                     std::to_string(h.tax_year));
  }
  validate_household(h);
  (void)wi_status_key(h.filing.status);  // no qualifying surviving spouse status in Wisconsin
  const HouseholdIncome& in = h.income;
  const bool joint = h.filing.status == FilingStatus::MarriedJoint;
  WisconsinTax out;
  out.federal_agi = federal.agi;

  // Additions: federally tax-exempt interest, except bonds Wisconsin also exempts.
  out.addition_state_municipal_interest = in.tax_exempt_interest - in.tax_exempt_interest_wi_exempt;

  // Subtractions.
  out.subtraction_social_security = federal.taxable_social_security;
  out.subtraction_us_government_interest = in.us_government_interest;
  if (in.long_term_capital_gains > Money{}) {
    out.subtraction_capital_gain =
        multiply(in.long_term_capital_gains, rules.decimal("wi.capital_gain_exclusion.rate"));
  }

  const std::int64_t age67 = rules.integer("wi.retirement_subtraction.age");
  const bool primary67 = at_least_age_by_dec_31(h.primary.birth, age67, h.tax_year);
  const bool spouse67 = joint && h.spouse && at_least_age_by_dec_31(h.spouse->birth, age67, h.tax_year);
  if (joint && primary67 && spouse67) {
    out.retirement_subtraction_limit = rules.money("wi.retirement_subtraction.joint_limit");
  } else if (primary67 || spouse67) {
    out.retirement_subtraction_limit = rules.money("wi.retirement_subtraction.individual_limit");
  }
  out.qualifying_retirement_income =
      in.pensions_annuities + (in.ira_distributions - in.qualified_charitable_distributions);
  if (options.roth_conversions_qualify_for_retirement_subtraction) {
    out.qualifying_retirement_income += in.roth_conversions;
  }
  out.subtraction_retirement = min(out.qualifying_retirement_income, out.retirement_subtraction_limit);
  out.credits_barred = out.subtraction_retirement > Money{};
  out.roth_conversions_counted = options.roth_conversions_qualify_for_retirement_subtraction &&
                                 in.roth_conversions > Money{} && out.retirement_subtraction_limit > Money{};

  out.wisconsin_income = federal.agi + out.addition_state_municipal_interest - out.subtraction_social_security -
                         out.subtraction_us_government_interest - out.subtraction_capital_gain -
                         out.subtraction_retirement;

  // Standard deduction and exemptions.
  out.standard_deduction = wisconsin_standard_deduction(rules, h.filing.status, clamp_zero(out.wisconsin_income));
  const Money personal = rules.money("wi.exemption.personal");
  const Money age65 = rules.money("wi.exemption.age_65");
  const int people = joint ? 2 : 1;
  int over65 = at_least_age_by_dec_31(h.primary.birth, 65, h.tax_year) ? 1 : 0;
  if (joint && h.spouse && at_least_age_by_dec_31(h.spouse->birth, 65, h.tax_year)) ++over65;
  out.exemptions = personal * people + age65 * over65;

  out.taxable_income = clamp_zero(out.wisconsin_income - out.standard_deduction - out.exemptions);
  out.tax = income_tax(rules, h.filing.status, out.taxable_income);
  return out;
}

}  // namespace retiretier
