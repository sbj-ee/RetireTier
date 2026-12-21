#include "retiretier/state_tax.hpp"

#include <algorithm>
#include <string>

#include "retiretier/decimal.hpp"
#include "retiretier/filing.hpp"

namespace retiretier {
namespace {

Money clamp_zero(Money m) { return m < Money{} ? Money{} : m; }

bool at_least_age_by_dec_31(const Date& birth, int age, int year) { return birth.year + age <= year; }

std::string az_status_key(FilingStatus s) {
  if (s == FilingStatus::QualifyingSurvivingSpouse) return "single";
  return status_key(s);
}

}  // namespace

const std::vector<std::string>& supported_states() {
  static const std::vector<std::string> kStates = {"us-wi", "us-az", "us-fl", "us-tn", "us-tx"};
  return kStates;
}

bool is_supported_state(std::string_view jurisdiction) {
  const auto& all = supported_states();
  return std::find(all.begin(), all.end(), jurisdiction) != all.end();
}

std::string_view state_display_name(std::string_view jurisdiction) {
  if (jurisdiction == "us-wi") return "Wisconsin";
  if (jurisdiction == "us-tn") return "Tennessee";
  if (jurisdiction == "us-fl") return "Florida";
  if (jurisdiction == "us-tx") return "Texas";
  if (jurisdiction == "us-az") return "Arizona";
  return jurisdiction;
}

std::string_view state_primary_rule_prefix(std::string_view jurisdiction) {
  if (jurisdiction == "us-wi") return "wi.brackets";
  if (jurisdiction == "us-az") return "az.income_tax.rate";
  if (jurisdiction == "us-tn") return "tn.income_tax.rate";
  if (jurisdiction == "us-fl") return "fl.income_tax.rate";
  if (jurisdiction == "us-tx") return "tx.income_tax.rate";
  return "";
}

WisconsinTax arizona_household_tax(Rules az_rules, const HouseholdYear& household, const HouseholdTax& federal) {
  const HouseholdIncome& in = household.income;
  const bool joint = household.filing.status == FilingStatus::MarriedJoint;

  WisconsinTax out;
  out.jurisdiction = "us-az";
  out.federal_agi = federal.agi;

  // A.R.S. § 43-1021(3): non-Arizona state and municipal bond interest.
  const Money non_az_muni = clamp_zero(in.tax_exempt_interest - in.tax_exempt_interest_wi_exempt);
  if (non_az_muni > Money{}) {
    out.addition_state_municipal_interest =
        multiply(non_az_muni, az_rules.decimal("az.municipal_interest.non_az_taxable_fraction"));
  }

  // A.R.S. § 43-1022(4): U.S. government obligation interest.
  if (in.us_government_interest > Money{}) {
    out.subtraction_us_government_interest =
        multiply(in.us_government_interest, az_rules.decimal("az.us_government_interest.exempt_fraction"));
  }

  // A.R.S. § 43-1022(10): 100% subtraction of IRC § 86 Social Security benefits.
  if (federal.taxable_social_security > Money{}) {
    out.subtraction_social_security =
        multiply(federal.taxable_social_security, az_rules.decimal("az.social_security.exempt_fraction"));
  }

  out.wisconsin_income = federal.agi + out.addition_state_municipal_interest -
                         out.subtraction_us_government_interest - out.subtraction_social_security;

  // A.R.S. § 43-1041(A) & (H): optional standard deduction conforming to
  // the federal basic standard deduction.
  out.standard_deduction = az_rules.money("az.standard_deduction." + az_status_key(household.filing.status));

  // A.R.S. § 43-1023(E): $2,100 exemption per taxpayer (and spouse on a joint
  // return) who has attained age 65 before the close of the taxable year and is
  // not claimed as a dependent.
  int n_age_65 = 0;
  if (at_least_age_by_dec_31(household.primary.birth, 65, household.tax_year)) {
    ++n_age_65;
  }
  if (joint && household.spouse &&
      at_least_age_by_dec_31(household.spouse->birth, 65, household.tax_year)) {
    ++n_age_65;
  }
  if (n_age_65 > 0) {
    const Money per_person = az_rules.money("az.exemption.age_65");
    out.exemptions = Money::from_cents(per_person.cents() * n_age_65);
  }

  out.taxable_income = clamp_zero(out.wisconsin_income - out.standard_deduction - out.exemptions);

  // A.R.S. § 43-1011: flat 2.5% individual income tax rate.
  const Decimal rate = az_rules.decimal("az.income_tax.rate");
  out.tax_before_credits = multiply(out.taxable_income, rate);
  out.net_tax = out.tax_before_credits;
  out.tax = out.net_tax;
  return out;
}

WisconsinTax zero_income_tax_state(Rules state_rules, const HouseholdYear& /*household*/,
                                   const HouseholdTax& federal) {
  const std::string& jur = state_rules.jurisdiction();
  std::string rule_id;
  if (jur == "us-tn") {
    rule_id = "tn.income_tax.rate";
  } else if (jur == "us-fl") {
    rule_id = "fl.income_tax.rate";
  } else if (jur == "us-tx") {
    rule_id = "tx.income_tax.rate";
  } else {
    throw RulesError("not a zero-income-tax state jurisdiction: " + jur);
  }

  // Read the statutory 0% rate rule so citations are traced.
  const Decimal rate = state_rules.decimal(rule_id);

  WisconsinTax out;
  out.jurisdiction = jur;
  out.federal_agi = federal.agi;
  out.wisconsin_income = Money{};
  out.taxable_income = Money{};
  out.tax_before_credits = multiply(Money{}, rate);
  out.net_tax = out.tax_before_credits;
  out.tax = out.net_tax;
  return out;
}

WisconsinTax state_household_tax(Rules state_rules, const HouseholdYear& household, const HouseholdTax& federal,
                                 const WisconsinOptions& wi_options, bool owes_federal_amt) {
  const std::string& jur = state_rules.jurisdiction();
  if (jur == "us-wi") {
    WisconsinTax out = wisconsin_household_tax(state_rules, household, federal, wi_options, owes_federal_amt);
    out.jurisdiction = "us-wi";
    return out;
  }
  if (jur == "us-az") {
    return arizona_household_tax(state_rules, household, federal);
  }
  if (jur == "us-tn" || jur == "us-fl" || jur == "us-tx") {
    return zero_income_tax_state(state_rules, household, federal);
  }
  throw RulesError("unsupported state jurisdiction: " + jur);
}

}  // namespace retiretier
