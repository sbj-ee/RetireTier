#pragma once

#include <optional>

#include "retiretier/date.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// One person on the return.
struct Filer {
  Date birth;
  bool blind = false;
};

// A household's income for one tax year. All amounts are for the whole
// return and must be non-negative, except the two capital gain amounts.
struct HouseholdIncome {
  Money wages;
  Money taxable_interest;
  Money us_government_interest;  // part of taxable_interest from U.S. obligations (not taxed by Wisconsin)
  Money tax_exempt_interest;     // not taxed, but counts toward SS and IRMAA
  Money tax_exempt_interest_wi_exempt;  // part of tax_exempt_interest also exempt for Wisconsin
                                        // (only specific bonds; Schedule AD line 1). The rest is
                                        // taxed by Wisconsin.
  Money pensions_annuities;      // taxable amount
  Money ira_distributions;       // gross traditional IRA / 401(k) withdrawals, incl. QCDs
  Money qualified_charitable_distributions;  // part of ira_distributions paid to charity
  Money roth_conversions;        // fully taxable (no after-tax basis assumed)
  Money other_ordinary_income;   // anything else taxed at ordinary rates
  Money ordinary_dividends;      // Form 1040 line 3b, all dividends
  Money qualified_dividends;     // line 3a, the part of ordinary_dividends taxed at capital gain rates
  // Net gain (or, negative, loss) for the year within each holding period,
  // before carryovers: Schedule D lines 1a-5 and 8a-13. Long-term includes
  // capital gain distributions.
  Money long_term_capital_gains;
  Money short_term_capital_gains;  // a net short-term gain is taxed at ordinary rates
  // Capital loss carryovers from last year, as positive amounts (Schedule D
  // lines 6 and 14; see HouseholdTax for this year's).
  Money capital_loss_carryover_short;
  Money capital_loss_carryover_long;
  // Wisconsin keeps its own carryovers (Schedule WD lines 7 and 16).
  Money wi_capital_loss_carryover_short;
  Money wi_capital_loss_carryover_long;
  Money social_security_benefits;  // net benefits, all SSA-1099s (box 5)
  Money adjustments;             // Schedule 1 adjustments to income
};

// What Wisconsin's credits are figured from, for the whole return; all
// non-negative. Used only by Wisconsin (federal itemizing is
// HouseholdYear::itemized_deductions).
struct WisconsinCreditInputs {
  // School property tax credit (s. 71.07(9)): property taxes paid in the
  // year on the principal dwelling, and rent paid for it.
  Money property_tax;
  Money rent_heat_included;
  Money rent_heat_not_included;
  // Itemized deduction credit (s. 71.07(5), Schedule 1), as on a federal
  // Schedule A figured as if itemizing: medical and dental expenses before
  // the 7.5% AGI floor (less insurance Wisconsin lets you subtract),
  // interest paid (home mortgage; not on a second home outside Wisconsin),
  // gifts to charity (not QCDs, which are excluded from income instead).
  Money medical_expenses;
  Money interest_paid;
  Money charitable_gifts;
  bool any() const {
    return property_tax > Money{} || rent_heat_included > Money{} || rent_heat_not_included > Money{} ||
           medical_expenses > Money{} || interest_paid > Money{} || charitable_gifts > Money{};
  }
};

struct HouseholdYear {
  int tax_year = 0;
  Filing filing;
  Filer primary;
  std::optional<Filer> spouse;  // required for, and only for, married filing jointly
  HouseholdIncome income;
  std::optional<Money> itemized_deductions;  // used when larger than the standard deduction
  WisconsinCreditInputs wi_credit_inputs;
};

// Every step from income to tax, as on Form 1040.
struct HouseholdTax {
  // Schedule D: net short-term (line 7) and long-term (line 15) gain or
  // loss after carryovers, and their total (line 16).
  Money net_short_term;
  Money net_long_term;
  Money net_capital_gain_or_loss;
  // Form 1040 line 7: the net gain, or the loss allowed this year (Schedule
  // D line 21: at most $3,000, $1,500 married filing separately).
  Money capital_gain_or_loss;
  // Capital Loss Carryover Worksheet: what carries to next year.
  Money capital_loss_carryover_short_next;
  Money capital_loss_carryover_long_next;
  Money income_before_social_security;  // all income but Social Security, QCDs excluded
  Money provisional_income;             // Pub. 915 Worksheet 1 line 8
  Money taxable_social_security;
  Money agi;
  Money standard_deduction;
  bool itemized = false;                // itemized deductions exceeded the standard one
  Money deduction;                      // the larger of the two
  int senior_qualified_individuals = 0;
  Money senior_deduction;
  Money taxable_income;
  // Qualified Dividends and Capital Gain Tax Worksheet (Form 1040 line 16):
  // taxable income splits into ordinary income (rate schedule) and
  // preferential income (qualified dividends + the smaller of net long-term
  // gain and net gain, when both are gains) stacked
  // on top of it, taxed at 0%, 15% and 20%.
  Money ordinary_taxable_income;  // worksheet line 5
  Money preferential_income;      // line 10: the part of taxable income taxed at 0/15/20
  Money taxed_at_0;               // line 9
  Money taxed_at_15;              // line 17
  Money taxed_at_20;              // line 20
  Money federal_income_tax;       // line 16: regular tax (worksheet line 25)
  // Net investment income tax (Form 8960): 3.8% of the lesser of net
  // investment income and MAGI over the threshold.
  Money net_investment_income;  // taxable interest + dividends + line 7 (an allowed loss reduces it), not below 0
  Money niit;
  Money total_federal_tax() const { return federal_income_tax + niit; }
  // AGI + tax-exempt interest: what SSA uses for IRMAA two years later.
  Money irmaa_magi;
  MagiRecord irmaa_record() const { return MagiRecord{irmaa_magi, filing}; }
  Filing filing;
};

// Throws std::invalid_argument for inconsistent household input (see
// federal_household_tax).
void validate_household(const HouseholdYear& household);

// Federal income tax for one household year, using the federal rules for
// that year (load or resolve them for household.tax_year). Steps:
//   1. capital gains and losses (Schedule D): each holding period less its
//      carryover, then netted; a net loss is allowed up to $3,000 ($1,500
//      married filing separately) and the rest carries over
//      income = wages + interest + dividends + Form 1040 line 7 + pensions
//      + (IRA - QCD) + Roth conversions + other
//   2. taxable Social Security (Pub. 915 Worksheet 1), with tax-exempt
//      interest counted
//   3. AGI = ordinary income + taxable SS - adjustments
//   4. deduction = max(standard deduction with 65+/blind amounts, itemized)
//   5. senior deduction (2025-2028) on MAGI = AGI
//   6. taxable income = AGI - deduction - senior deduction, not below 0
//   7. regular tax: the rate schedule on ordinary taxable income, plus
//      0/15/20% on qualified dividends and net capital gain stacked on
//      top (Qualified Dividends and Capital Gain Tax Worksheet)
//   8. NIIT on the lesser of net investment income and AGI over the
//      threshold (IRA distributions and Social Security are not investment
//      income; no deductions are allocated against it; the allowed capital
//      loss reduces it, Reg. 1.1411-4(d)(3) Example 1)
//   9. IRMAA MAGI = AGI + tax-exempt interest
//  10. carryovers to next year (Capital Loss Carryover Worksheet, from
//      taxable income before the zero floor)
// Out of scope so far, so not computed: 25%/28% gains (collectibles,
// unrecaptured section 1250 gain), credits, AMT, the QCD annual limit and
// age test, after-tax IRA basis, and foreign income exclusions. State
// tax is separate: see wisconsin_tax.hpp. Throws std::invalid_argument for inconsistent input (negative
// amounts, QCDs above IRA distributions, a spouse on a non-joint return, a
// joint return without one) and RulesError if the rules do not match
// household.tax_year or are not federal.
HouseholdTax federal_household_tax(Rules federal_rules, const HouseholdYear& household);

}  // namespace retiretier
