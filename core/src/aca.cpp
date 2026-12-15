#include "retiretier/aca.hpp"

#include <stdexcept>
#include <string>

#include "retiretier/int128.hpp"

namespace retiretier {

namespace {

// Whole dollars, nearest (Form 8962 is filled in whole dollars).
Money nearest_dollar(Money m) {
  return Money::from_cents(detail::to_i64(detail::round_div(static_cast<detail::i128>(m.cents()), 100)) * 100);
}

// A rate as ten-thousandths (0.0996 -> 996); the table has four decimals.
std::int64_t ten_thousandths(const Decimal& d) {
  const detail::i128 n = static_cast<detail::i128>(d.units()) * 10000;
  if (n % d.denominator() != 0) throw std::invalid_argument("aca.applicable_percentage: more than four decimals");
  return detail::to_i64(n / d.denominator());
}

}  // namespace

Money poverty_line(Rules rules, int family_size) {
  if (family_size < 1) throw std::invalid_argument("poverty_line: family size of at least 1");
  return rules.money("aca.poverty_line.first_person") +
         rules.money("aca.poverty_line.each_additional") * (family_size - 1);
}

Money aca_household_income(const HouseholdYear& household, const HouseholdTax& tax) {
  return tax.irmaa_magi + household.income.social_security_benefits - tax.taxable_social_security;
}

int household_income_percent(Money household_income, Money poverty_line) {
  if (poverty_line <= Money{}) throw std::invalid_argument("household_income_percent: poverty line must be positive");
  if (household_income > poverty_line * 4) return 401;
  if (household_income <= Money{}) return 0;
  return static_cast<int>(household_income.cents() * 100 / poverty_line.cents());
}

Decimal applicable_figure(Rules rules, int percent) {
  const auto& limits = rules.table("aca.household_income_percent");
  if (percent < limits.at("minimum").get<int>() || percent > limits.at("maximum").get<int>()) {
    throw std::invalid_argument("applicable_figure: " + std::to_string(percent) + "% of the poverty line has no credit");
  }
  for (const auto& row : rules.table("aca.applicable_percentage")) {
    const int lo = row.at("percent_at_least").get<int>();
    const bool last = row.contains("percent_at_most");
    const int hi = last ? row.at("percent_at_most").get<int>() : row.at("percent_below").get<int>();
    if (percent < lo || (last ? percent > hi : percent >= hi)) continue;
    const std::int64_t initial = ten_thousandths(Decimal::parse(row.at("initial").get<std::string>()));
    const std::int64_t final_ = ten_thousandths(Decimal::parse(row.at("final").get<std::string>()));
    // initial + (percent - lo) / (hi - lo) x (final - initial), to the nearest 0.0001.
    const std::int64_t width = hi - lo;
    const detail::i128 n = static_cast<detail::i128>(initial) * width + static_cast<detail::i128>(percent - lo) * (final_ - initial);
    const std::int64_t figure = detail::to_i64(detail::round_div(n, width));
    return Decimal::from_units(figure, 4);
  }
  throw std::invalid_argument("aca.applicable_percentage: no row for " + std::to_string(percent) + "%");
}

Decimal age_rating_factor(Rules rules, int age) {
  if (age < 0) throw std::invalid_argument("age_rating_factor: negative age");
  for (const auto& row : rules.table("aca.age_rating_curve")) {
    if (age < row.at("age_at_least").get<int>()) continue;
    if (row.contains("age_at_most") && age > row.at("age_at_most").get<int>()) continue;
    return Decimal::parse(row.at("factor").get<std::string>());
  }
  throw std::invalid_argument("aca.age_rating_curve: no row for age " + std::to_string(age));
}

PremiumTaxCredit premium_tax_credit(Rules rules, Money household_income, int family_size,
                                    const std::array<CoverageMonth, 12>& months) {
  PremiumTaxCredit r;
  r.household_income = nearest_dollar(max(household_income, Money{}));
  r.poverty_line = poverty_line(rules, family_size);
  r.income_percent = household_income_percent(r.household_income, r.poverty_line);
  const auto& limits = rules.table("aca.household_income_percent");
  r.eligible = r.income_percent >= limits.at("minimum").get<int>() && r.income_percent <= limits.at("maximum").get<int>();
  Money benchmark_total;
  bool same_all_year = true;
  for (const auto& m : months) {
    if (m.enrollment_premium < Money{} || m.benchmark_premium < Money{}) {
      throw std::invalid_argument("premium_tax_credit: premiums must not be negative");
    }
    if (m.enrollment_premium > Money{}) ++r.coverage_months;
    r.enrollment_premiums += m.enrollment_premium;
    benchmark_total += m.benchmark_premium;
    same_all_year = same_all_year && m.enrollment_premium == months[0].enrollment_premium &&
                    m.benchmark_premium == months[0].benchmark_premium;
  }
  if (!r.eligible || r.coverage_months == 0) return r;
  r.applicable_figure = applicable_figure(rules, r.income_percent);
  // Line 8a: household income x the figure, to the nearest dollar in one step
  // (rounding to cents first could round twice); 8b: 8a / 12, nearest dollar.
  const detail::i128 product = static_cast<detail::i128>(r.household_income.cents()) * r.applicable_figure.units();
  r.annual_contribution = Money::dollars(
      detail::to_i64(detail::round_div(product, static_cast<detail::i128>(r.applicable_figure.denominator()) * 100)));
  r.monthly_contribution = Money::dollars(
      detail::to_i64(detail::round_div(static_cast<detail::i128>(r.annual_contribution.cents() / 100), 12)));
  r.annual_method = r.coverage_months == 12 && same_all_year;
  if (r.annual_method) {
    // Line 11: (d) = benchmark - contribution, not below 0; (e) = smaller of premiums and (d).
    r.credit = min(r.enrollment_premiums, max(benchmark_total - r.annual_contribution, Money{}));
  } else {
    for (const auto& m : months) {
      if (m.enrollment_premium == Money{}) continue;
      r.credit += min(m.enrollment_premium, max(m.benchmark_premium - r.monthly_contribution, Money{}));
    }
  }
  return r;
}

}  // namespace retiretier
