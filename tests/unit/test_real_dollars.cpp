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

TEST_CASE("real dollars: a chosen base year deflates later years and inflates earlier ones", "[real][base-year]") {
  const Decimal infl = Decimal::parse("0.025");
  // Base year before the plan: everything is deflated further than to the start year.
  const Deflator early(infl, 2026, 2036, 2024);
  CHECK(early.base_year() == 2024);
  CHECK(early.flow(Money::dollars(100000), 2024) == Money::dollars(100000));
  CHECK(early.flow(Money::dollars(100000), 2026) == Money::from_cents(9518144));   // / 1.025^2
  CHECK(early.flow(Money::dollars(100000), 2036) == Money::from_cents(7435559));   // / 1.025^12
  CHECK(early.end_of_year(Money::dollars(100000), 2025) == Money::from_cents(9518144));
  // Base year inside the plan: earlier years are inflated.
  const Deflator mid(infl, 2026, 2036, 2030);
  CHECK(mid.flow(Money::dollars(100000), 2030) == Money::dollars(100000));
  CHECK(mid.flow(Money::dollars(100000), 2026) == Money::from_cents(11038129));  // x 1.025^4
  CHECK(mid.flow(Money::dollars(100000), 2028) == Money::from_cents(10506250));   // x 1.025^2
  CHECK(mid.end_of_year(Money::dollars(100000), 2029) == Money::dollars(100000));
  CHECK(mid.flow(Money::dollars(100000), 2036) == Money::from_cents(8622969));     // / 1.025^6
  // Base year after the plan.
  const Deflator late(infl, 2026, 2030, 2040);
  CHECK(late.flow(Money::dollars(100000), 2030) == Money::from_cents(12800845));
  CHECK_THROWS(late.flow(Money::dollars(1), 2025));
  CHECK_THROWS(early.end_of_year(Money::dollars(1), 2037));
  // The start year as base is the old deflator, exactly.
  const Deflator same(infl, 2026, 2056, 2026);
  const Deflator old(infl, 2026, 2056);
  for (int y = 2026; y <= 2056; ++y) {
    CHECK(same.flow(Money::from_cents(123456789), y) == old.flow(Money::from_cents(123456789), y));
    CHECK(same.end_of_year(Money::from_cents(987654321), y) == old.end_of_year(Money::from_cents(987654321), y));
  }
  // Zero inflation: the base year changes nothing.
  CHECK(Deflator(Decimal{}, 2026, 2030, 2020).flow(Money::parse("1234.56"), 2030) == Money::parse("1234.56"));
}

TEST_CASE("real dollars: to_base_year_dollars", "[real][base-year][plan]") {
  auto doc = test::read_json(test::source_dir() / "docs/example-aca.json");
  doc.erase("variants");
  doc.erase("name");
  doc["inflation"] = "0.025";
  const Plan plan = plan_from_json(doc);
  const PlanResult nominal = run_plan(plan, test::rules_dir());
  const Decimal infl = plan_inflation(plan);
  const PlanResult start = to_start_year_dollars(plan, nominal, infl);
  const PlanResult same = to_base_year_dollars(plan, nominal, infl, plan.start_year);
  REQUIRE(same.years.size() == start.years.size());
  for (std::size_t k = 0; k < same.years.size(); ++k) {
    CHECK(same.years[k].total_tax == start.years[k].total_tax);
    CHECK(same.years[k].spending == start.years[k].spending);
    CHECK(same.years[k].cash_end == start.years[k].cash_end);
  }
  CHECK(same.total == start.total);
  CHECK(same.ending_after_tax == start.ending_after_tax);

  const Deflator d2024(infl, plan.start_year, plan.end_year, 2024);
  const PlanResult b2024 = to_base_year_dollars(plan, nominal, infl, 2024);
  const Deflator d2030(infl, plan.start_year, plan.end_year, 2030);
  const PlanResult b2030 = to_base_year_dollars(plan, nominal, infl, 2030);
  Money total = {};
  for (std::size_t k = 0; k < nominal.years.size(); ++k) {
    const auto& n = nominal.years[k];
    INFO(n.year);
    CHECK(b2024.years[k].spending == d2024.flow(n.spending, n.year));
    CHECK(b2024.years[k].federal.irmaa_magi == d2024.flow(n.federal.irmaa_magi, n.year));
    CHECK(b2024.years[k].cash_end == d2024.end_of_year(n.cash_end, n.year));
    CHECK(b2030.years[k].total_tax == d2030.flow(n.total_tax, n.year));
    CHECK(b2030.years[k].people[0].roth_end == d2030.end_of_year(n.people[0].roth_end, n.year));
    // Two years before the start: start-year dollars divided by 1.025^2.
    CHECK(b2024.years[k].spending <= start.years[k].spending);
    total += b2030.years[k].total_tax;
  }
  CHECK(b2030.total == total);
  CHECK(b2030.years[0].spending > nominal.years[0].spending);  // inflated back to 2030
  CHECK(*b2024.ending_after_tax == d2024.end_of_year(*nominal.ending_after_tax, plan.end_year));
}

TEST_CASE("real dollars: inflation by year", "[real][inflation]") {
  // 10% during 2026, 2.5% otherwise.
  const Deflator d(Decimal::parse("0.025"), 2026, 2028, 2026, {{2026, Decimal::parse("0.10")}});
  CHECK(d.flow(Money::dollars(100000), 2026) == Money::dollars(100000));
  CHECK(d.flow(Money::dollars(100000), 2027) == Money::parse("90909.09"));
  CHECK(d.end_of_year(Money::dollars(100000), 2026) == Money::parse("90909.09"));
  CHECK(d.end_of_year(Money::dollars(100000), 2027) == Money::parse("88691.80"));  // / 1.1275
  // Back from a later base year: 2027 dollars of a 2026 amount.
  const Deflator back(Decimal::parse("0.025"), 2026, 2028, 2027, {{2026, Decimal::parse("0.10")}});
  CHECK(back.flow(Money::dollars(100000), 2026) == Money::dollars(110000));
}
