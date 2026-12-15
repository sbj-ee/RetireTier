#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "../test_support.hpp"
#include "retiretier/aca.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {
const RuleSet& rules_for(int year) {
  static const RuleSet r2026 = RuleSet::load_file(test::rules_dir() / "us-federal/2026.json");
  static const RuleSet r2027 = RuleSet::load_file(test::rules_dir() / "us-federal/2027.json");
  return year == 2026 ? r2026 : r2027;
}
Rules fed(int year) { return Rules::untraced(rules_for(year)); }
Decimal d(const char* s) { return Decimal::parse(s); }
}  // namespace

TEST_CASE("aca: poverty line and household income percentage", "[aca]") {
  // Form 8962 (2026) Table 1-1 uses the 2025 guidelines.
  CHECK(poverty_line(fed(2026), 1) == Money::dollars(15650));
  CHECK(poverty_line(fed(2026), 2) == Money::dollars(21150));
  CHECK(poverty_line(fed(2026), 8) == Money::dollars(54150));
  CHECK(poverty_line(fed(2027), 2) == Money::dollars(21640));
  CHECK_THROWS(poverty_line(fed(2026), 0));
  // Worksheet 2: drop the fraction; over 400%: 401.
  CHECK(household_income_percent(Money::dollars(31248), Money::dollars(31300)) == 99);   // 0.9983
  CHECK(household_income_percent(Money::dollars(29057), Money::dollars(15650)) == 185);  // 1.8566
  CHECK(household_income_percent(Money::dollars(62600), Money::dollars(15650)) == 400);
  CHECK(household_income_percent(Money::parse("62600.01"), Money::dollars(15650)) == 401);
  CHECK(household_income_percent(Money{}, Money::dollars(15650)) == 0);
}

TEST_CASE("aca: applicable figure matches Form 8962 Table 2", "[aca]") {
  const Rules r = fed(2026);
  // Rows of the 2026 Table 2 (every row was checked against the formula separately).
  CHECK(applicable_figure(r, 100) == d("0.0210"));
  CHECK(applicable_figure(r, 132) == d("0.0210"));
  CHECK(applicable_figure(r, 133) == d("0.0314"));
  CHECK(applicable_figure(r, 134) == d("0.0320"));
  CHECK(applicable_figure(r, 149) == d("0.0413"));
  CHECK(applicable_figure(r, 150) == d("0.0419"));
  CHECK(applicable_figure(r, 151) == d("0.0424"));
  CHECK(applicable_figure(r, 175) == d("0.0540"));  // 0.05395 exactly: rounds up
  CHECK(applicable_figure(r, 201) == d("0.0664"));
  CHECK(applicable_figure(r, 263) == d("0.0884"));
  CHECK(applicable_figure(r, 299) == d("0.0993"));
  CHECK(applicable_figure(r, 300) == d("0.0996"));
  CHECK(applicable_figure(r, 400) == d("0.0996"));
  CHECK_THROWS_WITH(applicable_figure(r, 401), ContainsSubstring("no credit"));
  CHECK_THROWS_WITH(applicable_figure(r, 99), ContainsSubstring("no credit"));
  // 2027 (Rev. Proc. 2026-26): 3.23% + 7/17 x 1.07% = 3.6706% -> 0.0367.
  CHECK(applicable_figure(fed(2027), 140) == d("0.0367"));
  CHECK(applicable_figure(fed(2027), 350) == d("0.1022"));
}

TEST_CASE("aca: age rating factors", "[aca]") {
  const Rules r = fed(2026);
  CHECK(age_rating_factor(r, 10) == d("0.765"));
  CHECK(age_rating_factor(r, 20) == d("0.970"));
  CHECK(age_rating_factor(r, 21) == d("1.000"));
  CHECK(age_rating_factor(r, 40) == d("1.278"));
  CHECK(age_rating_factor(r, 60) == d("2.714"));
  CHECK(age_rating_factor(r, 63) == d("2.952"));
  CHECK(age_rating_factor(r, 64) == d("3.000"));
  CHECK(age_rating_factor(r, 80) == d("3.000"));
}

TEST_CASE("aca: the credit, annual and monthly", "[aca]") {
  const Rules r = fed(2026);
  std::array<CoverageMonth, 12> months{};
  for (auto& m : months) m = {Money::dollars(800), Money::dollars(850)};
  // Single, $40,000: 255% -> 0.0844 + 5/50 x 0.0152 = 0.08592 -> 0.0859.
  auto p = premium_tax_credit(r, Money::dollars(40000), 1, months);
  CHECK(p.eligible);
  CHECK(p.income_percent == 255);
  CHECK(p.applicable_figure == d("0.0859"));
  CHECK(p.annual_contribution == Money::dollars(3436));
  CHECK(p.monthly_contribution == Money::dollars(286));
  CHECK(p.annual_method);
  // Line 11: min(9,600, 10,200 - 3,436).
  CHECK(p.credit == Money::dollars(6764));
  CHECK(p.net_premiums() == Money::dollars(2836));

  // The benchmark less the contribution exceeds the premium: the premium is the limit.
  for (auto& m : months) m = {Money::dollars(300), Money::dollars(850)};
  CHECK(premium_tax_credit(r, Money::dollars(40000), 1, months).credit == Money::dollars(3600));

  // Coverage for part of the year: monthly, with line 8b.
  months = {};
  for (int i = 0; i < 5; ++i) months[static_cast<std::size_t>(i)] = {Money::dollars(800), Money::dollars(850)};
  p = premium_tax_credit(r, Money::dollars(40000), 1, months);
  CHECK_FALSE(p.annual_method);
  CHECK(p.coverage_months == 5);
  CHECK(p.credit == Money::dollars(5 * (850 - 286)));

  // Over 400%: no credit, the premiums are paid in full.
  p = premium_tax_credit(r, Money::dollars(62601), 1, months);
  CHECK_FALSE(p.eligible);
  CHECK(p.income_percent == 401);
  CHECK(p.credit == Money{});
  CHECK(p.net_premiums() == Money::dollars(4000));
  // Household income is rounded to whole dollars first: 62,600.49 is 400%.
  CHECK(premium_tax_credit(r, Money::parse("62600.49"), 1, months).eligible);

  months[0].enrollment_premium = Money::dollars(-1);
  CHECK_THROWS_WITH(premium_tax_credit(r, Money::dollars(40000), 1, months), ContainsSubstring("negative"));
}

TEST_CASE("aca: household income adds tax-exempt interest and untaxed Social Security", "[aca]") {
  HouseholdYear h;
  h.income.social_security_benefits = Money::dollars(30000);
  HouseholdTax t;
  t.irmaa_magi = Money::dollars(55000);  // AGI + tax-exempt interest
  t.taxable_social_security = Money::dollars(18000);
  CHECK(aca_household_income(h, t) == Money::dollars(67000));
}
