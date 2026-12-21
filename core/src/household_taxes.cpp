#include "retiretier/household_taxes.hpp"
#include "retiretier/state_tax.hpp"

#include <utility>

namespace retiretier {
namespace {

// The Wisconsin return from the first federal pass, then the federal
// return with that Wisconsin tax. `owes_federal_amt` waives Wisconsin's
// IRC 68 limitation.
HouseholdTaxes with_state(Rules federal_rules, Rules state_rules, const HouseholdYear& household,
                          const HouseholdYear& state_household, const HouseholdTax& first,
                          const WisconsinOptions& wi_options, bool owes_federal_amt) {
  HouseholdTaxes out;
  out.household = household;
  out.household.expenses.state_income_tax = Money{};
  out.state = state_household_tax(state_rules, state_household, first, wi_options, owes_federal_amt);
  // A given itemized_deductions total already has whatever taxes it has.
  if (out.state->net_tax == Money{} || household.itemized_deductions) {
    out.federal = first;
    return out;
  }
  out.household.expenses.state_income_tax = out.state->net_tax;
  // When the standard deduction still wins with the state tax on Schedule
  // A, nothing else on the return moves (AGI, the senior deduction, the
  // non-itemizer charitable deduction and AMT do not depend on it):
  // Schedule A's own lines are all that change, so a second full pass is
  // not needed. Not with AMT owed: a larger Schedule A can then pay even
  // below the standard deduction.
  if (!first.itemized && first.amt.amt == Money{}) {
    ScheduleA a = figure_schedule_a(federal_rules, out.household, first.agi, first.senior_deduction);
    if (a.total <= first.standard_deduction + first.charitable_deduction) {
      out.federal = first;
      out.federal.schedule_a = std::move(a);
      return out;
    }
  }
  out.federal = federal_household_tax(federal_rules, out.household);
  return out;
}

}  // namespace

HouseholdTaxes household_taxes(Rules federal_rules, const Rules* state_rules, const HouseholdYear& household,
                               const WisconsinOptions& wi_options) {
  if (!state_rules) {
    HouseholdTaxes out;
    out.household = household;
    out.federal = federal_household_tax(federal_rules, household);
    return out;
  }
  // AGI does not depend on the state tax, so a first federal pass without
  // it is all the state return needs.
  HouseholdYear without_state_tax = household;
  without_state_tax.expenses.state_income_tax = Money{};
  const HouseholdTax first = federal_household_tax(federal_rules, without_state_tax);
  HouseholdYear state_household = without_state_tax;
  if (household.filing.status == FilingStatus::QualifyingSurvivingSpouse) {
    state_household.filing = Filing{FilingStatus::Single, false};
  }
  HouseholdTaxes out =
      with_state(federal_rules, *state_rules, household, state_household, first, wi_options, false);
  // Owing federal AMT waives Wisconsin's IRC 68 limitation. Without it the
  // Wisconsin tax is lower, which can raise regular federal tax (less state
  // tax on Schedule A) and so lower AMT: keep the waiver only if AMT is
  // still owed with it.
  if (out.federal.amt.amt > Money{} && out.state->itemized_limitation > Money{}) {
    HouseholdTaxes waived =
        with_state(federal_rules, *state_rules, household, state_household, first, wi_options, true);
    if (waived.federal.amt.amt > Money{}) return waived;
    out.state->itemized_limitation_waiver_undone = true;
  }
  return out;
}

}  // namespace retiretier
