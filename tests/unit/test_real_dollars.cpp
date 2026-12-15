#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "../test_support.hpp"
#include "retiretier/real_dollars.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("real dollars: the deflator matches exact division", "[real]") {
  // Expected: cents / (1 + inflation)^k with exact fractions, to the nearest cent.
  const Deflator d(Decimal::parse("0.025"), 2026, 2056);
  CHECK(d.flow(Money::dollars(100000), 2026) == Money::dollars(100000));
  CHECK(d.flow(Money::dollars(100000), 2036) == Money::from_cents(7811984));
  CHECK(d.end_of_year(Money::dollars(100000), 2035) == Money::from_cents(7811984));
  CHECK(d.end_of_year(Money::dollars(100000), 2056) == Money::from_cents(4651148));
  CHECK(d.flow(Money::from_cents(99), 2056) == Money::from_cents(47));
  CHECK(d.flow(Money::dollars(-100000), 2036) == Money::from_cents(-7811984));
  CHECK(Deflator(Decimal::parse("0.03"), 2026, 2027).end_of_year(Money::from_cents(123456789), 2026) ==
        Money::from_cents(119860960));
  CHECK(Deflator(Decimal::parse("0.0275"), 2026, 2041).flow(Money::dollars(2500000), 2041) ==
        Money::from_cents(166422695));
  CHECK(Deflator(Decimal::parse("0.5"), 2026, 2026).flow(Money::from_cents(5), 2027) == Money::from_cents(3));
  // No inflation: unchanged.
  const Deflator zero(Decimal{}, 2026, 2030);
  CHECK(zero.end_of_year(Money::parse("1234.56"), 2030) == Money::parse("1234.56"));
  CHECK_THROWS(d.flow(Money::dollars(1), 2025));
  CHECK_THROWS(d.end_of_year(Money::dollars(1), 2057));
  CHECK_THROWS_WITH(Deflator(Decimal::parse("-1"), 2026, 2030), ContainsSubstring("above -1"));
}

TEST_CASE("real dollars: a plan's results", "[real][plan]") {
  const auto doc = test::read_json(test::source_dir() / "docs/example-aca.json");
  auto base = doc;
  base.erase("variants");
  base.erase("name");
  base["inflation"] = "0.025";
  const Plan plan = plan_from_json(base);
  CHECK(plan_inflation(plan) == Decimal::parse("0.025"));
  const PlanResult nominal = run_plan(plan, test::rules_dir());
  const PlanResult real = to_start_year_dollars(plan, nominal, plan_inflation(plan));
  const Deflator d(Decimal::parse("0.025"), plan.start_year, plan.end_year);
  REQUIRE(real.years.size() == nominal.years.size());
  Money total, unfunded, credit;
  for (std::size_t k = 0; k < real.years.size(); ++k) {
    const auto& n = nominal.years[k];
    const auto& r = real.years[k];
    INFO(n.year);
    CHECK(r.total_tax == d.flow(n.total_tax, n.year));
    CHECK(r.spending == d.flow(n.spending, n.year));
    CHECK(r.federal.agi == d.flow(n.federal.agi, n.year));
    CHECK(r.cash_end == d.end_of_year(n.cash_end, n.year));
    CHECK(r.people[0].traditional_end == d.end_of_year(n.people[0].traditional_end, n.year));
    CHECK(r.people[1].social_security == d.flow(n.people[1].social_security, n.year));
    CHECK(r.health_premiums == d.flow(n.health_premiums, n.year));
    total += r.total_tax;
    unfunded += r.unfunded;
    if (r.premium_tax_credit) credit += r.premium_tax_credit->credit;
    CHECK(r.notes == n.notes);
  }
  // Spending is given in start-year dollars and grows at 2.5%: constant in real terms (to a cent a year).
  CHECK(real.years[0].spending == Money::dollars(70000));
  CHECK(real.years[10].spending >= Money::parse("69999.90"));
  CHECK(real.years[10].spending <= Money::parse("70000.10"));
  CHECK(real.total == total);
  CHECK(real.total_unfunded == unfunded);
  CHECK(real.total_premium_tax_credit == credit);
  CHECK(*real.ending_after_tax == d.end_of_year(*nominal.ending_after_tax, plan.end_year));
  CHECK(*real.ending_after_tax < *nominal.ending_after_tax);

  // Unset: rules_growth.cpi_u; zero inflation leaves everything as it was.
  base.erase("inflation");
  base["rules_growth"] = {{"cpi_u", "0.03"}};
  CHECK(plan_inflation(plan_from_json(base)) == Decimal::parse("0.03"));
  const PlanResult same = to_start_year_dollars(plan, nominal, Decimal{});
  CHECK(same.total == nominal.total);
  CHECK(*same.ending_after_tax == *nominal.ending_after_tax);

  base["inflation"] = "-1";
  CHECK_THROWS_WITH(plan_from_json(base), ContainsSubstring("inflation must be above -1"));
}
