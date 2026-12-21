#pragma once

#include <optional>

#include "retiretier/household_tax.hpp"
#include "retiretier/rules.hpp"
#include "retiretier/wisconsin_tax.hpp"

namespace retiretier {

// A household year's federal and state returns.
struct HouseholdTaxes {
  HouseholdYear household;  // as taxed: expenses.state_income_tax is the state's tax
  HouseholdTax federal;
  std::optional<WisconsinTax> state;
};

// Federal and state income tax for one household year, figured in the
// order the returns are: federal income through AGI; the Wisconsin return
// from it (Wisconsin reads federal AGI and the capital gain or loss,
// nothing that depends on deductions); then federal Schedule A with that
// Wisconsin tax as state income tax paid in the year (line 5a: withholding
// and estimates are taken to cover the year's tax, so no refund or balance
// due moves between years). With no state rules, the household's own
// expenses.state_income_tax is used. When the federal return owes AMT, the
// Wisconsin return is figured again without its IRC 68 limitation, and
// the federal return again with that tax (kept if AMT is still owed).
// A qualifying surviving spouse files
// the Wisconsin return as single (Wisconsin has no such status).
// `state_rules` must be rules for a supported state (us-wi, us-tn, us-fl,
// us-tx, us-az) for the same year, or null.
HouseholdTaxes household_taxes(Rules federal_rules, const Rules* state_rules, const HouseholdYear& household,
                               const WisconsinOptions& wi_options = {});

}  // namespace retiretier
