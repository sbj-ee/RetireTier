#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>

#include "../test_support.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/strategy_search.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {

std::vector<NamedPlan> aca_plans() { return plans_from_json(test::read_json(test::source_dir() / "docs/example-aca.json")); }

// What the search measures, from an ordinary run of the plan.
SearchRun rerun(const Plan& p, RulesCache& cache, const Decimal& inflation) {
  const PlanResult r = to_start_year_dollars(p, run_plan(p, cache), inflation);
  SearchRun s;
  s.value = *r.ending_after_tax;
  s.tax = r.total;
  s.unfunded = r.total_unfunded;
  return s;
}

}  // namespace

TEST_CASE("search: labels and applying a strategy", "[search]") {
  Strategy s;
  CHECK(s.label() == "no conversions");
  s.fill_rate = Decimal::parse("0.12");
  s.max_irmaa_tier = 0;
  s.max_aca_income_percent = 400;
  s.limit_withdrawals = true;
  s.withdrawal_order = WithdrawalOrder::TraditionalFirst;
  CHECK(s.label() == "fill 12%, IRMAA tier 0, ACA 400%, withdrawals limited, traditional first");
  s.fill_rate = Decimal::parse("0.375");
  CHECK(s.label().rfind("fill 37.5%,", 0) == 0);
  s.fill_rate = Decimal::parse("0.1");
  CHECK(s.label().rfind("fill 10%,", 0) == 0);

  Plan base = aca_plans()[0].plan;
  base.conversions.first_year = 2027;
  base.withdrawal_limits.max_bracket_rate = Decimal::parse("0.22");
  const Plan p = apply_strategy(base, s);
  CHECK(p.conversions.kind == ConversionStrategy::Kind::FillBracket);
  CHECK(p.conversions.fill_rate == Decimal::parse("0.1"));
  CHECK(p.conversions.max_irmaa_tier == 0);
  CHECK(p.conversions.max_aca_income_percent == 400);
  CHECK(p.conversions.first_year == 2027);  // kept
  CHECK(p.withdrawal_limits.max_irmaa_tier == 0);
  CHECK(p.withdrawal_limits.max_aca_income_percent == 400);
  CHECK_FALSE(p.withdrawal_limits.max_bracket_rate);  // replaced
  CHECK(p.withdrawal_order == WithdrawalOrder::TraditionalFirst);

  const Plan none = apply_strategy(base, Strategy{});
  CHECK(none.conversions.kind == ConversionStrategy::Kind::None);
  CHECK_FALSE(none.conversions.max_aca_income_percent);
  CHECK_FALSE(none.withdrawal_limits.any());
}

TEST_CASE("search: the ACA example", "[search]") {
  const auto plans = aca_plans();
  const Plan& plan = plans[0].plan;
  const Decimal inflation = plan_inflation(plan);
  RulesCache cache(test::rules_dir());
  SearchSpec spec;
  spec.inflation = inflation;
  const SearchResult r = search_strategies(plan, spec, cache);

  // Per window: 5 fill rates; caps: none, IRMAA 0/1, ACA 400 and both (6); limits only
  // with a cap; caps only with something to cap. No brokerage: one order. Windows: the
  // plan's own, until Social Security, before Medicare, after Marketplace (until RMDs is
  // the whole plan here): 4 x 4 x 11 with conversions, and 6 without.
  CHECK(r.combinations == 182);
  std::size_t counted = 0;
  for (const auto& run : r.runs) counted += 1 + run.alike.size();
  CHECK(counted == r.combinations);
  CHECK(r.after_tax);

  // Sorted, and every run is what an ordinary run of its strategy gives.
  for (std::size_t k = 0; k < r.runs.size(); ++k) {
    const auto& run = r.runs[k];
    INFO(run.strategy.label());
    if (k > 0) CHECK_FALSE(ranks_ahead(run, r.runs[k - 1]));
    const SearchRun again = rerun(apply_strategy(plan, run.strategy), cache, inflation);
    CHECK(run.value == again.value);
    CHECK(run.tax == again.tax);
    CHECK(run.unfunded == again.unfunded);
    for (const auto& s : run.alike) CHECK(rerun(apply_strategy(plan, s), cache, inflation).value == run.value);
  }

  // The best equals the best variant written by hand (fill 12%, credit kept, spending too).
  CHECK(r.runs[0].strategy.label() == "fill 12%, ACA 400%, withdrawals limited");
  CHECK(r.runs[0].value == rerun(plans[2].plan, cache, inflation).value);
  CHECK(r.runs[0].roth_years > 0);

  // The plan as written: its rank counts the runs ahead of it.
  CHECK(r.as_written.value == rerun(plan, cache, inflation).value);
  const auto ahead = std::count_if(r.runs.begin(), r.runs.end(), [&](const SearchRun& x) { return ranks_ahead(x, r.as_written); });
  CHECK(r.as_written_rank == static_cast<std::size_t>(ahead) + 1);
  CHECK(r.as_written_rank > 1);

  // Nominal: the same order and strategies.
  const SearchResult n = search_strategies(plan, SearchSpec{}, cache);
  REQUIRE(n.runs.size() == r.runs.size());
  for (std::size_t k = 0; k < n.runs.size(); ++k) CHECK(n.runs[k].strategy.label() == r.runs[k].strategy.label());
  CHECK(n.runs[0].value > r.runs[0].value);
}

TEST_CASE("search: dimensions, defaults and errors", "[search]") {
  auto doc = test::read_json(test::source_dir() / "docs/example-brokerage.json");
  doc.erase("variants");
  const Plan plan = plan_from_json(doc);
  RulesCache cache(test::rules_dir());

  SearchSpec spec;
  spec.fill_rates = {std::nullopt, Decimal::parse("0.12")};
  spec.irmaa_tiers = {std::nullopt, 0};
  spec.window_names = {"plan"};
  const SearchResult r = search_strategies(plan, spec, cache);
  // No Marketplace: no ACA cap. A brokerage account: both orders.
  // none: 1 + (limited, IRMAA 0) 1; fill 12%: 2 + 1. Times 2 orders.
  CHECK(r.combinations == 10);
  bool traditional_first = false;
  for (const auto& run : r.runs) {
    CHECK_FALSE(run.strategy.max_aca_income_percent);
    traditional_first = traditional_first || run.strategy.withdrawal_order == WithdrawalOrder::TraditionalFirst;
    for (const auto& s : run.alike) {
      traditional_first = traditional_first || s.withdrawal_order == WithdrawalOrder::TraditionalFirst;
    }
  }
  CHECK(traditional_first);

  spec.fill_rates = {Decimal::parse("0.15")};
  CHECK_THROWS_WITH(search_strategies(plan, spec, cache), ContainsSubstring("search: fill 15%"));

  auto no_spending = doc;
  no_spending.erase("spending");
  for (const char* k : {"brokerage", "cash_balance", "cash_return", "spending_growth", "withdrawal_order"}) no_spending.erase(k);
  SearchSpec limited;
  limited.limit_withdrawals = {true};
  CHECK_THROWS_WITH(search_strategies(plan_from_json(no_spending), limited, cache), ContainsSubstring("needs spending"));
}

TEST_CASE("search: years left unfunded rank last", "[search]") {
  SearchRun funded, short_a, short_b;
  funded.value = Money::dollars(1);
  short_a.value = Money::dollars(900000);
  short_a.unfunded = Money::dollars(10);
  short_b.value = Money::dollars(5);
  short_b.unfunded = Money::dollars(5);
  CHECK(ranks_ahead(funded, short_a));
  CHECK(ranks_ahead(short_b, short_a));
  SearchRun cheaper = funded;
  cheaper.tax = Money::dollars(-1);
  CHECK(ranks_ahead(cheaper, funded));
  CHECK_FALSE(ranks_ahead(funded, funded));
}

TEST_CASE("search: conversion windows from the plan's milestones", "[search][windows]") {
  const Plan plan = aca_plans()[0].plan;  // Pat 1966-05 and Lee 1968-02, both claiming at 67, Marketplace before Medicare
  RulesCache cache(test::rules_dir());
  const auto w = conversion_windows(plan, cache);
  REQUIRE(w.size() == 4);
  CHECK(w[0].name.empty());  // the plan's own years
  CHECK(w[0].first_year == 2026);
  CHECK(w[0].last_year == 2040);
  CHECK(w[0].label().empty());
  // Pat reaches 67 in May 2033: Social Security from 2033.
  CHECK(w[1].label() == "until Social Security (2026-2032)");
  // Pat reaches 65 in May 2031.
  CHECK(w[2].label() == "before Medicare (2026-2030)");
  // Lee's Medicare starts February 2033, so Marketplace coverage runs into 2033: the first clear year is 2034.
  CHECK(w[3].name == "after Marketplace");
  CHECK(w[3].first_year == 2034);
  CHECK(w[3].last_year == 2040);

  // By name; a range; until RMDs here is the whole plan (Pat's first RMD year is 2041).
  const auto named = conversion_windows(plan, cache, {"rmd", "2027-2030", "2038-2050"});
  REQUIRE(named.size() == 3);
  CHECK(named[0].label() == "until RMDs (2026-2040)");
  CHECK(named[1].label() == "in 2027-2030");
  CHECK(named[2].first_year == 2038);
  CHECK(named[2].last_year == 2040);  // clipped to the plan
  CHECK_THROWS_WITH(conversion_windows(plan, cache, {"2041-2045"}), ContainsSubstring("leaves no plan years"));
  CHECK_THROWS_WITH(conversion_windows(plan, cache, {"soon"}), ContainsSubstring("not \"soon\""));
  CHECK_THROWS_WITH(conversion_windows(plan, cache, {"2030"}), ContainsSubstring("YYYY-YYYY"));

  // Applied: the window sets the conversion years; the plan's own keeps them.
  Strategy s;
  s.fill_rate = Decimal::parse("0.12");
  s.window = w[1];
  const Plan p = apply_strategy(plan, s);
  CHECK(p.conversions.first_year == 2026);
  CHECK(p.conversions.last_year == 2032);
  CHECK(s.label() == "fill 12% until Social Security (2026-2032)");
  const PlanResult r = run_plan(p, cache);
  for (const auto& y : r.years) {
    INFO(y.year);
    if (y.year > 2032) CHECK(y.people[0].conversion + y.people[1].conversion == Money{});
  }
  s.window = w[0];
  CHECK_FALSE(apply_strategy(plan, s).conversions.last_year);

  // A plan whose Social Security has started: no window before it.
  Plan started = plan;
  for (auto& person : started.people) {
    person.social_security_pia.reset();
    person.social_security_claim_age.reset();
    person.social_security_annual = Money::dollars(20000);
    person.social_security_start_year = 2020;
  }
  for (const auto& x : conversion_windows(started, cache)) CHECK(x.name != "until Social Security");
  CHECK_THROWS_WITH(conversion_windows(started, cache, {"ss"}), ContainsSubstring("leaves no plan years"));
}
