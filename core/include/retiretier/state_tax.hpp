#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "retiretier/household_tax.hpp"
#include "retiretier/rules.hpp"
#include "retiretier/wisconsin_tax.hpp"

namespace retiretier {

// Supported state jurisdictions: Wisconsin, Tennessee, Florida, Texas, Arizona.
const std::vector<std::string>& supported_states();
bool is_supported_state(std::string_view jurisdiction);
std::string_view state_display_name(std::string_view jurisdiction);
// Primary rule prefix for a supported state's income tax rate/brackets
// (for citation lookup and summaries).
std::string_view state_primary_rule_prefix(std::string_view jurisdiction);

// Arizona Form 140 resident individual income tax (A.R.S. §§ 43-1011, 43-1021,
// 43-1022, 43-1023, 43-1041):
//   - Starts from federal AGI
//   - Adds non-Arizona municipal bond interest (A.R.S. § 43-1021(3))
//   - Subtracts U.S. government obligation interest (A.R.S. § 43-1022(4))
//   - Subtracts 100% of taxable Social Security benefits (A.R.S. § 43-1022(10))
//   - Subtracts the Arizona optional standard deduction conforming to the
//     federal basic standard deduction (A.R.S. § 43-1041(A) & (H))
//   - Subtracts the $2,100 age-65+ exemption per qualifying taxpayer/spouse
//     (A.R.S. § 43-1023(E))
//   - Applies the flat 2.5% tax rate (A.R.S. § 43-1011)
WisconsinTax arizona_household_tax(Rules az_rules, const HouseholdYear& household, const HouseholdTax& federal);

// Zero-income-tax state return (Tennessee, Florida, Texas): reads the
// jurisdiction's statutory 0% rate rule so the citation is traced and returns
// $0 state tax.
WisconsinTax zero_income_tax_state(Rules state_rules, const HouseholdYear& household, const HouseholdTax& federal);

// Dispatch a state individual income tax return by state_rules.jurisdiction().
// Supports us-wi, us-tn, us-fl, us-tx, and us-az; throws RulesError otherwise.
WisconsinTax state_household_tax(Rules state_rules, const HouseholdYear& household, const HouseholdTax& federal,
                                 const WisconsinOptions& wi_options = {}, bool owes_federal_amt = false);

}  // namespace retiretier
