#include "tierline/medicare.hpp"

#include <limits>
#include <stdexcept>

namespace tierline {

YearMonth medicare_start(const Date& birth, int eligibility_age) {
  if (!is_valid_date(birth.year, birth.month, birth.day)) throw std::invalid_argument("invalid birth date");
  YearMonth start{birth.year + eligibility_age, birth.month};
  // Someone born on the 1st attains the age the day before, so coverage
  // starts the month before the birthday month.
  if (birth.day == 1) start = start.previous();
  return start;
}

YearMonth medicare_start(const RuleSet& rules, const Date& birth) {
  const auto age = rules.integer("medicare.eligibility_age");
  if (age < 0 || age > 120) throw RulesError("medicare.eligibility_age out of range");
  return medicare_start(birth, static_cast<int>(age));
}

int months_covered_in_year(const YearMonth& start, int year) {
  if (year < start.year) return 0;
  if (year > start.year) return 12;
  return 13 - start.month;
}

}  // namespace tierline
