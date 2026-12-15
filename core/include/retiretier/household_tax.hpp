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
// return and must be non-negative.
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
  // Net gains for the year, after netting within each holding period
  // (losses are not modeled, so both are non-negative). Long-term gains
  // include capital gain distributions.
  Money long_term_capital_gains;
  Money short_term_capital_gains;  // taxed at ordinary rates
  Money social_security_benefits;  // net benefits, all SSA-1099s (box 5)
  Money adjustments;             // Schedule 1 adjustments to income
};

struct HouseholdYear {
  int tax_year = 0;
  Filing filing;
  Filer primary;
  std::optional<Filer> spouse;  // required for, and only for, married filing jointly
  HouseholdIncome income;
  std::optional<Money> itemized_deductions;  // used when larger than the standard deduction
};

// Every step from income to tax, as on Form 1040.
struct HouseholdTax {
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
  // preferential income (qualified dividends + net long-term gain) stacked
  // on top of it, taxed at 0%, 15% and 20%.
  Money ordinary_taxable_income;  // worksheet line 5
  Money preferential_income;      // line 10: the part of taxable income taxed at 0/15/20
  Money taxed_at_0;               // line 9
  Money taxed_at_15;              // line 17
  Money taxed_at_20;              // line 20
  Money federal_income_tax;       // line 16: regular tax (worksheet line 25)
  // Net investment income tax (Form 8960): 3.8% of the lesser of net
  // investment income and MAGI over the threshold.
  Money net_investment_income;  // taxable interest + dividends + gains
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
//   1. income = wages + interest + dividends + capital gains + pensions
//      + (IRA - QCD) + Roth conversions + other
//   2. taxable Social Security (Pub. 915 Worksheet 1), with tax-exempt
//      interest counted
//   3. AGI = ordinary income + taxable SS - adjustments
//   4. deduction = max(standard deduction with 65+/blind amounts, itemized)
//   5. senior deduction (2025-2028) on MAGI = AGI
//   6. taxable income = AGI - deduction - senior deduction, not below 0
//   7. regular tax: the rate schedule on ordinary taxable income, plus
//      0/15/20% on qualified dividends and net long-term gain stacked on
//      top (Qualified Dividends and Capital Gain Tax Worksheet)
//   8. NIIT on the lesser of net investment income and AGI over the
//      threshold (IRA distributions and Social Security are not investment
//      income; no deductions are allocated against it)
//   9. IRMAA MAGI = AGI + tax-exempt interest
// Out of scope so far, so not computed: capital losses (and the $3,000
// ordinary offset and carryovers), 25%/28% gains (collectibles,
// unrecaptured section 1250 gain), credits, AMT, the QCD annual limit and
// age test, after-tax IRA basis, and foreign income exclusions. State
// tax is separate: see wisconsin_tax.hpp. Throws std::invalid_argument for inconsistent input (negative
// amounts, QCDs above IRA distributions, a spouse on a non-joint return, a
// joint return without one) and RulesError if the rules do not match
// household.tax_year or are not federal.
HouseholdTax federal_household_tax(Rules federal_rules, const HouseholdYear& household);

}  // namespace retiretier
