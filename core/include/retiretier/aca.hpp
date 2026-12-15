#pragma once

#include <array>

#include "retiretier/decimal.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

// The premium tax credit for Marketplace (ACA) coverage: IRC 36B, 26 CFR
// 1.36B-1 to -3, computed as on Form 8962. Rules: aca.* in us-federal.

namespace retiretier {

// Form 8962 line 4: the poverty line for a family of `family_size` (48
// contiguous states and DC), from the guideline in effect when open
// enrollment for the year begins.
Money poverty_line(Rules rules, int family_size);

// Household income (line 3) for the credit: modified AGI, which is AGI plus
// tax-exempt interest plus the Social Security benefits left out of income
// (1.36B-1(e)(2)).
Money aca_household_income(const HouseholdYear& household, const HouseholdTax& tax);

// Line 5 (Worksheet 2): household income as a whole percentage of the
// poverty line, fractions dropped; 401 when over 400%.
int household_income_percent(Money household_income, Money poverty_line);

// Line 7: the applicable figure for a line 5 percentage from 100 to 400,
// linear within each band of the table, to four decimals (1.36B-3(g)(1)).
Decimal applicable_figure(Rules rules, int percent);

// Premium ratio for an age on the federal default age curve (a 21-year-old
// is 1.000; 64 and older 3.000).
Decimal age_rating_factor(Rules rules, int age);

// One month of Marketplace coverage for the household: the premiums of the
// plans enrolled in, and of the benchmark plan (the second-lowest-cost
// silver plan) for the same people. Zero enrollment: not a coverage month.
struct CoverageMonth {
  Money enrollment_premium;
  Money benchmark_premium;
};

struct PremiumTaxCredit {
  Money household_income;     // line 3, whole dollars
  Money poverty_line;         // line 4
  int income_percent = 0;     // line 5 (401: over 400%)
  bool eligible = false;      // line 5 from 100 to 400
  Decimal applicable_figure;  // line 7
  Money annual_contribution;  // line 8a
  Money monthly_contribution; // line 8b
  bool annual_method = false; // line 11 (the same coverage all year) instead of lines 12-23
  Money enrollment_premiums;  // the year's premiums
  Money credit;               // line 24
  int coverage_months = 0;
  Money net_premiums() const { return enrollment_premiums - credit; }
};

// The credit for a year, assuming the advance payments equaled it (a plan
// knows its own income, so there is nothing to repay or claim at filing).
// Below 100% of the poverty line there is no credit here (the exceptions
// for estimated income and lawfully present aliens are not modeled).
PremiumTaxCredit premium_tax_credit(Rules rules, Money household_income, int family_size,
                                    const std::array<CoverageMonth, 12>& months);

}  // namespace retiretier
