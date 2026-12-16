#include "retiretier/household_tax.hpp"

#include <stdexcept>
#include <string>

#include "retiretier/federal_tax.hpp"
#include "retiretier/senior_deduction.hpp"
#include "retiretier/social_security_tax.hpp"

namespace retiretier {
namespace {

void require_non_negative(const char* name, Money m) {
  if (m < Money{}) throw std::invalid_argument(std::string(name) + " must not be negative (got " + m.to_string() + ")");
}

}  // namespace

void validate_household(const HouseholdYear& h) {
  const HouseholdIncome& in = h.income;
  require_non_negative("wages", in.wages);
  require_non_negative("taxable_interest", in.taxable_interest);
  require_non_negative("tax_exempt_interest", in.tax_exempt_interest);
  require_non_negative("pensions_annuities", in.pensions_annuities);
  require_non_negative("ira_distributions", in.ira_distributions);
  require_non_negative("qualified_charitable_distributions", in.qualified_charitable_distributions);
  require_non_negative("roth_conversions", in.roth_conversions);
  require_non_negative("other_ordinary_income", in.other_ordinary_income);
  require_non_negative("social_security_benefits", in.social_security_benefits);
  require_non_negative("adjustments", in.adjustments);
  require_non_negative("ordinary_dividends", in.ordinary_dividends);
  require_non_negative("qualified_dividends", in.qualified_dividends);
  require_non_negative("capital_loss_carryover_short", in.capital_loss_carryover_short);
  require_non_negative("capital_loss_carryover_long", in.capital_loss_carryover_long);
  require_non_negative("wi_capital_loss_carryover_short", in.wi_capital_loss_carryover_short);
  require_non_negative("wi_capital_loss_carryover_long", in.wi_capital_loss_carryover_long);
  if (in.ordinary_dividends < in.qualified_dividends) {
    throw std::invalid_argument("qualified_dividends is part of ordinary_dividends and cannot exceed it");
  }
  require_non_negative("us_government_interest", in.us_government_interest);
  require_non_negative("tax_exempt_interest_wi_exempt", in.tax_exempt_interest_wi_exempt);
  if (in.taxable_interest < in.us_government_interest) {
    throw std::invalid_argument("us_government_interest is part of taxable_interest and cannot exceed it");
  }
  if (in.tax_exempt_interest < in.tax_exempt_interest_wi_exempt) {
    throw std::invalid_argument("tax_exempt_interest_wi_exempt is part of tax_exempt_interest and cannot exceed it");
  }
  if (h.income.ira_distributions < h.income.qualified_charitable_distributions) {
    throw std::invalid_argument("qualified_charitable_distributions cannot exceed ira_distributions");
  }
  if (h.itemized_deductions) require_non_negative("itemized_deductions", *h.itemized_deductions);
  const WisconsinCreditInputs& wi = h.wi_credit_inputs;
  require_non_negative("property_tax", wi.property_tax);
  require_non_negative("rent_heat_included", wi.rent_heat_included);
  require_non_negative("rent_heat_not_included", wi.rent_heat_not_included);
  require_non_negative("medical_expenses", wi.medical_expenses);
  require_non_negative("interest_paid", wi.interest_paid);
  require_non_negative("charitable_gifts", wi.charitable_gifts);
  const bool joint = h.filing.status == FilingStatus::MarriedJoint;
  if (joint && !h.spouse) throw std::invalid_argument("a joint return needs the spouse");
  if (!joint && h.spouse) {
    throw std::invalid_argument("only a joint return takes a spouse (status is " + status_key(h.filing.status) + ")");
  }
  (void)threshold_column(h.filing);  // validates lived_with_spouse
}

namespace {

// 65+ and blind boxes on Form 1040: the filer's own, plus the spouse's on
// a joint return.
int aged_or_blind_boxes(const HouseholdYear& h) {
  const auto boxes = [&](const Filer& f) {
    return (attained_age_by_year_end(f.birth, 65, h.tax_year) ? 1 : 0) + (f.blind ? 1 : 0);
  };
  return boxes(h.primary) + (h.spouse ? boxes(*h.spouse) : 0);
}

std::string niit_threshold_id(FilingStatus s) {
  switch (s) {
    case FilingStatus::MarriedJoint:
    case FilingStatus::QualifyingSurvivingSpouse:
      return "niit.threshold.joint";
    case FilingStatus::MarriedSeparate:
      return "niit.threshold.mfs";
    default:
      return "niit.threshold.other";
  }
}

// Qualified Dividends and Capital Gain Tax Worksheet (2025 Form 1040
// instructions, line 16), with exact schedule tax in place of the Tax
// Table. Line numbers in comments. With no preferential income it reduces
// to the rate schedule on all of taxable income, and no gains rules are read.
void apply_capital_gain_worksheet(Rules rules, FilingStatus status, const HouseholdIncome& in, HouseholdTax& out) {
  const Money line1 = out.taxable_income;
  // Line 3: the smaller of Schedule D lines 15 and 16, if both are gains.
  const Money line3 = out.net_long_term > Money{} && out.net_capital_gain_or_loss > Money{}
                          ? min(out.net_long_term, out.net_capital_gain_or_loss)
                          : Money{};
  const Money line4 = in.qualified_dividends + line3;
  const Money line5 = max(line1 - line4, Money{});
  out.ordinary_taxable_income = line5;
  if (line4 == Money{}) {
    out.federal_income_tax = income_tax(rules, status, line1);
    return;
  }
  const std::string key = federal_status_key(status);
  const Money line6 = rules.money("fed.capital_gains.zero_rate_max." + key);
  const Money line7 = min(line1, line6);
  const Money line8 = min(line5, line7);
  const Money line9 = line7 - line8;  // taxed at 0%
  const Money line10 = min(line1, line4);
  const Money line12 = line10 - line9;
  const Money line13 = rules.money("fed.capital_gains.fifteen_rate_max." + key);
  const Money line14 = min(line1, line13);
  const Money line15 = line5 + line9;
  const Money line16 = max(line14 - line15, Money{});
  const Money line17 = min(line12, line16);  // taxed at 15%
  const Money line18 = multiply(line17, rules.decimal("fed.capital_gains.rate_15"));
  const Money line19 = line9 + line17;
  const Money line20 = line10 - line19;  // taxed at 20%
  const Money line21 = multiply(line20, rules.decimal("fed.capital_gains.rate_20"));
  const Money line22 = income_tax(rules, status, line5);
  const Money line23 = line18 + line21 + line22;
  const Money line24 = income_tax(rules, status, line1);
  out.preferential_income = line10;
  out.taxed_at_0 = line9;
  out.taxed_at_15 = line17;
  out.taxed_at_20 = line20;
  out.federal_income_tax = min(line23, line24);
}

// Capital Loss Carryover Worksheet (Schedule D instructions), lines 1-13,
// computed for this year's return: what carries to next year.
// `taxable_before_floor` is Form 1040 line 15 as it would be if it could be
// negative.
void carryovers(Money taxable_before_floor, HouseholdTax& out) {
  if (out.net_capital_gain_or_loss >= Money{}) return;
  const Money zero;
  const Money line2 = -out.capital_gain_or_loss;
  const Money line3 = max(taxable_before_floor + line2, zero);
  const Money line4 = min(line2, line3);
  const Money line5 = max(-out.net_short_term, zero);
  if (line5 > zero) {
    const Money line6 = max(out.net_long_term, zero);
    out.capital_loss_carryover_short_next = max(line5 - (line4 + line6), zero);  // line 8
  }
  const Money line9 = max(-out.net_long_term, zero);
  if (line9 > zero) {
    const Money line10 = max(out.net_short_term, zero);
    const Money line11 = max(line4 - line5, zero);
    out.capital_loss_carryover_long_next = max(line9 - (line10 + line11), zero);  // line 13
  }
}

int senior_individuals(const HouseholdYear& h) {
  int n = attained_age_by_year_end(h.primary.birth, 65, h.tax_year) ? 1 : 0;
  if (h.spouse && attained_age_by_year_end(h.spouse->birth, 65, h.tax_year)) ++n;
  return n;
}

}  // namespace

HouseholdTax federal_household_tax(Rules rules, const HouseholdYear& h) {
  if (rules.jurisdiction() != "us-federal") {
    throw RulesError("federal_household_tax needs us-federal rules, not " + rules.jurisdiction());
  }
  if (rules.tax_year() != h.tax_year) {
    throw RulesError("rules are for " + std::to_string(rules.tax_year()) + " but the household year is " +
                     std::to_string(h.tax_year));
  }
  validate_household(h);
  const HouseholdIncome& in = h.income;
  HouseholdTax out;
  out.filing = h.filing;

  // 1. Capital gains and losses (Schedule D lines 7, 15, 16, 21; IRC 1211(b)).
  out.net_short_term = in.short_term_capital_gains - in.capital_loss_carryover_short;
  out.net_long_term = in.long_term_capital_gains - in.capital_loss_carryover_long;
  out.net_capital_gain_or_loss = out.net_short_term + out.net_long_term;
  out.capital_gain_or_loss = out.net_capital_gain_or_loss;
  if (out.net_capital_gain_or_loss < Money{}) {
    const Money limit = rules.money(h.filing.status == FilingStatus::MarriedSeparate ? "fed.capital_loss_limit.mfs"
                                                                                       : "fed.capital_loss_limit.other");
    out.capital_gain_or_loss = -min(-out.net_capital_gain_or_loss, limit);
  }

  // Income other than Social Security. QCDs are excluded from income
  // (IRC 408(d)(8)).
  out.income_before_social_security = in.wages + in.taxable_interest + in.ordinary_dividends +
                                      out.capital_gain_or_loss + in.pensions_annuities +
                                      (in.ira_distributions - in.qualified_charitable_distributions) +
                                      in.roth_conversions + in.other_ordinary_income;

  // 2. Taxable Social Security. Worksheet 1 lines 3-5: income other than
  // benefits, plus tax-exempt interest.
  const SsTaxResult ss = taxable_social_security(
      rules, SsTaxInput{in.social_security_benefits, out.income_before_social_security + in.tax_exempt_interest,
                        in.adjustments, h.filing});
  out.provisional_income = ss.provisional_income;
  out.taxable_social_security = ss.taxable_benefits;

  // 3. AGI. Adjustments can exceed income; AGI can then be negative.
  out.agi = out.income_before_social_security + out.taxable_social_security - in.adjustments;

  // 4. Standard or itemized deduction.
  out.standard_deduction = standard_deduction(rules, h.filing.status, aged_or_blind_boxes(h));
  out.itemized = h.itemized_deductions && out.standard_deduction < *h.itemized_deductions;
  out.deduction = out.itemized ? *h.itemized_deductions : out.standard_deduction;

  // 5. Senior deduction; its MAGI is AGI here (no foreign exclusions modeled).
  out.senior_qualified_individuals = senior_individuals(h);
  const Money senior_magi = out.agi > Money{} ? out.agi : Money{};
  out.senior_deduction = senior_deduction(rules, h.filing, out.senior_qualified_individuals, senior_magi);

  // 6-7. Taxable income and tax.
  const Money taxable = out.agi - out.deduction - out.senior_deduction;
  out.taxable_income = taxable > Money{} ? taxable : Money{};
  apply_capital_gain_worksheet(rules, h.filing.status, in, out);

  // 8. NIIT (IRC 1411). MAGI is AGI: no foreign exclusions are modeled.
  out.net_investment_income =
      max(in.taxable_interest + in.ordinary_dividends + out.capital_gain_or_loss, Money{});
  if (out.net_investment_income > Money{}) {
    const Money threshold = rules.money(niit_threshold_id(h.filing.status));
    const Money over = out.agi - threshold;
    if (over > Money{}) out.niit = multiply(min(out.net_investment_income, over), rules.decimal("niit.rate"));
  }

  // 9. IRMAA MAGI.
  out.irmaa_magi = out.agi + in.tax_exempt_interest;

  // 10. Carryovers to next year.
  carryovers(taxable, out);
  return out;
}

}  // namespace retiretier
