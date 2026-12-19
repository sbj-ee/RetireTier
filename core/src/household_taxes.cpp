#include "retiretier/household_taxes.hpp"

#include <utility>

namespace retiretier {

HouseholdTaxes household_taxes(Rules federal_rules, const Rules* state_rules, const HouseholdYear& household,
                               const WisconsinOptions& wi_options) {
  HouseholdTaxes out;
  out.household = household;
  if (!state_rules) {
    out.federal = federal_household_tax(federal_rules, household);
    return out;
  }
  // AGI does not depend on the state tax, so a first federal pass without
  // it is all the state return needs.
  out.household.expenses.state_income_tax = Money{};
  const HouseholdTax first = federal_household_tax(federal_rules, out.household);
  HouseholdYear state_household = out.household;
  if (household.filing.status == FilingStatus::QualifyingSurvivingSpouse) {
    state_household.filing = Filing{FilingStatus::Single, false};
  }
  out.state = wisconsin_household_tax(*state_rules, state_household, first, wi_options);
  // A given itemized_deductions total already has whatever taxes it has.
  if (out.state->net_tax == Money{} || household.itemized_deductions) {
    out.federal = first;
    return out;
  }
  out.household.expenses.state_income_tax = out.state->net_tax;
  // When the standard deduction still wins with the state tax on Schedule
  // A, nothing else on the return moves (AGI, the senior deduction and the
  // non-itemizer charitable deduction do not depend on it): Schedule A's
  // own lines are all that change, so a second full pass is not needed.
  if (!first.itemized) {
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

}  // namespace retiretier
