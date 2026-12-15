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

  // 1. Ordinary income. QCDs are excluded from income (IRC 408(d)(8)).
  out.income_before_social_security = in.wages + in.taxable_interest + in.pensions_annuities +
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
  out.federal_income_tax = income_tax(rules, h.filing.status, out.taxable_income);

  // 8. IRMAA MAGI.
  out.irmaa_magi = out.agi + in.tax_exempt_interest;
  return out;
}

}  // namespace retiretier
