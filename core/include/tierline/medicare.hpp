#pragma once

#include "tierline/date.hpp"
#include "tierline/rules.hpp"

namespace tierline {

// First month of Medicare Part A coverage for someone who signs up during
// the initial enrollment period before their 65th-birthday month: the month
// they turn 65, or the month before if the birthday is on the 1st. This
// scaffold assumes Part B starts the same month (timely enrollment).
YearMonth medicare_start(const Date& birth, int eligibility_age = 65);
YearMonth medicare_start(const RuleSet& rules, const Date& birth);

// Months of coverage in a calendar year (0-12) given the start month.
int months_covered_in_year(const YearMonth& start, int year);

}  // namespace tierline
