#include "tierline/rmd.hpp"

#include <stdexcept>
#include <string>

namespace tierline {

std::optional<ApplicableAge> rmd_applicable_age(const RuleSet& rules, const Date& birth) {
  const auto& table = rules.table("rmd.applicable_age");
  for (const auto& row : table) {
    if (row.contains("born_on_or_after") && birth < Date::parse(row["born_on_or_after"].get<std::string>())) continue;
    if (row.contains("born_before") && !(birth < Date::parse(row["born_before"].get<std::string>()))) continue;
    if (row.value("reserved", false)) return std::nullopt;
    const Decimal age = Decimal::parse(row.at("age").get<std::string>());
    // Ages are whole years or whole years plus one half.
    const std::int64_t half_years = age.units() * 2 / age.denominator();
    if (half_years * age.denominator() != age.units() * 2) throw RulesError("applicable age must be whole or half years");
    return ApplicableAge{static_cast<int>(half_years / 2), static_cast<int>(half_years % 2) * 6};
  }
  throw RulesError("rmd.applicable_age has no row for birth date " + birth.to_string());
}

int first_rmd_year(const Date& birth, const ApplicableAge& age) {
  const int month_index = birth.month - 1 + age.months;
  return birth.year + age.years + month_index / 12;
}

Date required_beginning_date(const Date& birth, const ApplicableAge& age) {
  return Date{first_rmd_year(birth, age) + 1, 4, 1};
}

Decimal uniform_lifetime_divisor(const RuleSet& rules, int age) {
  const auto& table = rules.table("rmd.uniform_lifetime");
  const int max_age = table.at("max_age").get<int>();
  const auto& divisors = table.at("divisors");
  const std::string key = std::to_string(age > max_age ? max_age : age);
  if (!divisors.contains(key)) throw RulesError("no Uniform Lifetime divisor for age " + std::to_string(age));
  return Decimal::parse(divisors[key].get<std::string>());
}

Money rmd_amount(Money prior_year_end_balance, const Decimal& divisor) {
  return divide(prior_year_end_balance, divisor);
}

}  // namespace tierline
