#pragma once

#include <optional>

#include "retiretier/date.hpp"
#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

struct ApplicableAge {
  int years = 0;
  int months = 0;  // 6 for age 70 1/2
};

// Applicable age for required minimum distributions, by date of birth
// (rule rmd.applicable_age). Returns nullopt where the law is unresolved:
// people born in 1959 are reserved in the final regulations.
std::optional<ApplicableAge> rmd_applicable_age(Rules rules, const Date& birth);

// Calendar year in which the person reaches the applicable age (their first
// distribution year).
int first_rmd_year(const Date& birth, const ApplicableAge& age);

// April 1 of the year after the first distribution year.
Date required_beginning_date(const Date& birth, const ApplicableAge& age);

// Uniform Lifetime Table divisor for an age (rule rmd.uniform_lifetime).
Decimal uniform_lifetime_divisor(Rules rules, int age);

// Prior year-end balance divided by the divisor, rounded to the cent.
Money rmd_amount(Money prior_year_end_balance, const Decimal& divisor);

}  // namespace retiretier
