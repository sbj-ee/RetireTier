#pragma once

#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"
#include "retiretier/plan.hpp"

// After-tax estate to heirs (SECURE 2.0 10-year rule), from a plan's ending
// balances. See docs/plan-format.md, "After-tax estate to heirs".

namespace retiretier {

// Used when the plan doesn't set heir_marginal_rate.
inline constexpr const char* kDefaultHeirMarginalRate = "0.24";

// The ending balances as heirs receive them, in the dollars of the result
// given (nominal, or start-year dollars after to_start_year_dollars).
struct HeirEstateSummary {
  Money traditional;         // traditional IRA / 401(k), pre-tax
  Money roth;                // Roth IRA / 401(k)
  Money brokerage;           // taxable brokerage, at market value
  Money brokerage_basis;     // its cost basis
  Money brokerage_gain_stepped_up;  // unrealized gain the step-up at death removes (not below 0)
  Money cash;
  // Mortgage principal still owed at the end, for information only: not
  // subtracted, because the home's value is not modeled as an asset.
  Money mortgage;
  Money gross_ending;        // traditional + Roth + brokerage + cash
  Decimal heir_marginal_rate;
  bool heir_rate_is_default = false;  // the plan doesn't set heir_marginal_rate
  // The estate tax due to the traditional balances (IRC 691(c)): heirs
  // deduct it, as an itemized deduction, from the income they take out.
  Money ird_deduction;
  // (Traditional balance - ird_deduction) x heir_marginal_rate, rounded to
  // the cent: the income tax heirs pay taking the inherited traditional
  // balance out within the 10 years, valued as one liquidation at that rate.
  Money traditional_heir_tax;
  Money traditional_after_tax;  // traditional - traditional_heir_tax
  // Roth and cash: no heir income tax. Brokerage: no tax on the gain built
  // up before death (step-up in basis, IRC 1014(a)).
  // The federal estate tax and charitable bequests at the end (the last
  // year's, on the whole estate, other assets included), in proportion to
  // the accounts' part of the estate: what comes out of these balances.
  Money estate_tax;
  Money charity;
  Money net_after_tax_estate;  // gross_ending - traditional_heir_tax - estate_tax - charity
};

Decimal heir_marginal_rate(const Plan& plan);  // the plan's, or the default
HeirEstateSummary heir_estate(const Plan& plan, const PlanResult& result);

}  // namespace retiretier
