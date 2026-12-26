#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>
#include <string>

#include "../test_support.hpp"
#include "retiretier/stress.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {

Decimal dec(const char* s) { return Decimal::parse(s); }

nlohmann::json history_doc() {
  return nlohmann::json::parse(R"({
    "schema_version": 1, "source": {"title": "test"},
    "years": [
      {"year": 2000, "stocks": "0.10", "bonds": "0.04", "bills": "0.02", "inflation": "0.02"},
      {"year": 2001, "stocks": "-0.20", "bonds": "0.06", "bills": "0.01", "inflation": "0.03"},
      {"year": 2002, "stocks": "0.25", "bonds": "-0.02", "bills": "0.00", "inflation": "0.01"},
      {"year": 2003, "stocks": "0.05", "bonds": "0.03", "bills": "0.03", "inflation": "0.20"}
    ]})");
}

// A single 75-year-old with spending, two years.
nlohmann::json plan_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2027, "filing_status": "single",
    "people": [{"name": "Sam", "birth_date": "1951-06-01", "traditional_balance": "400000",
                "social_security_annual": "30000", "social_security_start_year": 2016}],
    "magi_history": {"2024": {"magi": "50000", "filing_status": "single"},
                     "2025": {"magi": "50000", "filing_status": "single"}},
    "investment_return": "0.04", "ss_cola": "0.02",
    "spending": "40000", "cash_balance": "20000", "cash_return": "0.03",
    "ending_traditional_tax_rate": "0.2"
  })");
}

// a - b, at the 9 places returns have.
Decimal less(const Decimal& a, const Decimal& b) {
  const auto nano = [](const Decimal& d) {
    std::int64_t v = d.units();
    for (int k = d.scale(); k < 9; ++k) v *= 10;
    return v;
  };
  return Decimal::from_units(nano(a) - nano(b), 9);
}

StressSpec spec_of(const char* stocks, const char* inflation) {
  StressSpec s;
  s.stock_share = dec(stocks);
  s.inflation = dec(inflation);
  s.threads = 2;
  return s;
}

}  // namespace

TEST_CASE("stress: return history input checks", "[stress]") {
  CHECK(return_history_from_json(history_doc()).years.size() == 4);
  auto gap = history_doc();
  gap["years"][2]["year"] = 2005;
  CHECK_THROWS_WITH(return_history_from_json(gap), ContainsSubstring("consecutive"));
  auto wipeout = history_doc();
  wipeout["years"][1]["stocks"] = "-1";
  CHECK_THROWS_WITH(return_history_from_json(wipeout), ContainsSubstring("above -1"));
  auto missing = history_doc();
  missing["years"][0].erase("bills");
  CHECK_THROWS_WITH(return_history_from_json(missing), ContainsSubstring("missing bills"));
  auto number = history_doc();
  number["years"][0]["bonds"] = 0.04;
  CHECK_THROWS_WITH(return_history_from_json(number), ContainsSubstring("decimal string"));
  auto version = history_doc();
  version["schema_version"] = 2;
  CHECK_THROWS_WITH(return_history_from_json(version), ContainsSubstring("schema_version"));
  auto empty = history_doc();
  empty["years"] = nlohmann::json::array();
  CHECK_THROWS(return_history_from_json(empty));
}

TEST_CASE("stress: the committed history loads", "[stress]") {
  const auto h = load_return_history(test::source_dir() / "data/returns/us-annual.json");
  REQUIRE(h.years.front().year == 1928);
  CHECK(h.years.size() == static_cast<std::size_t>(h.years.back().year - 1928 + 1));
  CHECK(h.source.at("content_sha256").get<std::string>().size() == 64);
}

TEST_CASE("stress: historical windows and bootstrap draws", "[stress]") {
  const auto h = return_history_from_json(history_doc());
  auto spec = spec_of("0.5", "0.03");
  const auto w = stress_sequences(h, spec, 3);
  REQUIRE(w.size() == 2);
  CHECK(w[0].label == "2000-2002");
  CHECK(w[0].years == std::vector<int>{2000, 2001, 2002});
  CHECK(w[1].label == "2001-2003");
  CHECK(stress_sequences(h, spec, 4).size() == 1);
  CHECK_THROWS_WITH(stress_sequences(h, spec, 5), ContainsSubstring("use bootstrap"));

  spec.method = StressSpec::Method::Bootstrap;
  spec.runs = 50;
  spec.seed = 42;
  const auto a = stress_sequences(h, spec, 30);  // longer than the history: fine
  const auto b = stress_sequences(h, spec, 30);
  REQUIRE(a.size() == 50);
  CHECK(a.back().label == "#50");
  bool every_year_drawn[4] = {};
  for (std::size_t i = 0; i < a.size(); ++i) {
    CHECK(a[i].years == b[i].years);  // the same seed gives the same draws
    for (int y : a[i].years) {
      REQUIRE(y >= 2000);
      REQUIRE(y <= 2003);
      every_year_drawn[y - 2000] = true;
    }
  }
  CHECK((every_year_drawn[0] && every_year_drawn[1] && every_year_drawn[2] && every_year_drawn[3]));
  spec.seed = 43;
  CHECK(stress_sequences(h, spec, 30)[0].years != a[0].years);
  spec.runs = 0;
  CHECK_THROWS(stress_sequences(h, spec, 3));
}

TEST_CASE("stress: real returns put on the assumed inflation", "[stress]") {
  const auto h = return_history_from_json(history_doc());
  auto plan = plan_from_json(plan_doc());
  plan.brokerage = Brokerage{};
  plan.brokerage->dividend_yield = dec("0.02");
  const ReturnSequence seq{"x", {2000, 2003}};
  const auto r = sequence_returns(h, spec_of("0.5", "0.03"), seq, plan);
  REQUIRE(r.size() == 2);
  // 2000: real stocks 1.10 / 1.02 - 1 = 0.078431373, real bonds 1.04 / 1.02 - 1 = 0.019607843;
  // mix 0.049019608; x 1.03: 0.080490196. Bills 1.02 / 1.02: real 0, so cash earns the 3%.
  CHECK(r.at(2026).investment == dec("0.080490196"));
  CHECK(r.at(2026).cash == dec("0.03"));
  CHECK(r.at(2026).brokerage_price == dec("0.060490196"));
  // 2003: 20% inflation. Real stocks 1.05 / 1.20 - 1 = -0.125, bonds 1.03 / 1.20 - 1 = -0.141666667;
  // mix -0.1333333335 -> -0.133333334 (half away from zero); 0.866666666 x 1.03 = 0.892666666 (rounded),
  // so -0.107333334. Bills: 0.858333333 x 1.03 = 0.884083333, so -0.115916667.
  CHECK(r.at(2027).investment == dec("-0.107333334"));
  CHECK(r.at(2027).cash == dec("-0.115916667"));
  // All stocks, assuming the year's own inflation: the stock return itself (1.078431373 x 1.02 rounds to 1.1).
  const auto all = sequence_returns(h, spec_of("1", "0.02"), ReturnSequence{"y", {2000}}, plan);
  CHECK(all.at(2026).investment == dec("0.1"));
  CHECK_THROWS_WITH(sequence_returns(h, spec_of("1.1", "0"), seq, plan), ContainsSubstring("stock share"));
  CHECK_THROWS(sequence_returns(h, spec_of("0.5", "0"), ReturnSequence{"z", {1999}}, plan));
}

TEST_CASE("stress: a yearly fee comes out of every return except cash's", "[stress][fee]") {
  const auto h = return_history_from_json(history_doc());
  auto plan = plan_from_json(plan_doc());
  plan.brokerage = Brokerage{};
  plan.brokerage->dividend_yield = dec("0.02");
  plan.people[0].roth_stock_share = dec("1");
  const ReturnSequence seq{"x", {2000, 2001}};
  auto spec = spec_of("0.5", "0.03");
  spec.fee = dec("0.01");
  const auto r = sequence_returns(h, spec, seq, plan);
  // 2000 before the fee is 0.080490196 (as above): 1.080490196 x 0.99 = 1.06968529404.
  CHECK(r.at(2026).investment == dec("0.069685294"));
  CHECK(r.at(2026).traditional.at(0) == dec("0.069685294"));
  CHECK(r.at(2026).brokerage_price == dec("0.049685294"));
  CHECK(r.at(2026).cash == dec("0.03"));
  // All stocks: 1.078431373 x 1.03 = 1.110784314 (rounded), x 0.99 = 1.09967647086.
  CHECK(r.at(2026).roth.at(0) == dec("0.099676471"));

  // On the years' own inflation: 0.5 x 0.10 + 0.5 x 0.04 = 0.07; 1.07 x 0.99 = 1.0593.
  spec.historical_inflation = true;
  CHECK(sequence_returns(h, spec, seq, plan).at(2026).investment == dec("0.0593"));

  // Parametric: 1.07 x 0.99 = 1.0593, less the 2% yield for the price.
  const auto p = parametric_returns({dec("0.07"), dec("-0.999999999")}, plan, dec("0.01"));
  CHECK(p.at(2026).investment == dec("0.0593"));
  CHECK(p.at(2026).brokerage_price == dec("0.0393"));
  CHECK(p.at(2026).cash == plan.cash_return);
  CHECK(dec("-1") < p.at(2027).investment);

  for (const char* bad : {"-0.001", "0.5"}) {
    spec.fee = dec(bad);
    CHECK_THROWS_WITH(sequence_returns(h, spec, seq, plan), ContainsSubstring("0.005 is 0.5%"));
    CHECK_THROWS_WITH(parametric_returns({dec("0.07")}, plan, dec(bad)), ContainsSubstring("yearly fee"));
  }
}

TEST_CASE("stress: a fee leaves less in every run", "[stress][fee]") {
  const auto h = return_history_from_json(history_doc());
  const std::vector<NamedPlan> plans{{"base", plan_from_json(plan_doc())}};
  for (const auto method : {StressSpec::Method::Historical, StressSpec::Method::Bootstrap, StressSpec::Method::Parametric}) {
    auto spec = spec_of("0.6", "0.02");
    spec.method = method;
    spec.runs = 5;
    const auto without = run_stress(plans, h, spec, test::rules_dir());
    spec.fee = dec("0.01");
    const auto with = run_stress(plans, h, spec, test::rules_dir());
    REQUIRE(with.plans[0].runs.size() == without.plans[0].runs.size());
    for (std::size_t i = 0; i < with.plans[0].runs.size(); ++i) {
      CHECK(with.plans[0].runs[i].ending_after_tax_real < without.plans[0].runs[i].ending_after_tax_real);
    }
  }
}

TEST_CASE("stress: per-year returns in a plan", "[stress][plan]") {
  const Plan fixed = plan_from_json(plan_doc());
  Plan same = fixed;
  for (int y : {2026, 2027}) same.returns_by_year[y] = YearReturns{dec("0.04"), dec("0.03"), Decimal{}};
  const auto a = run_plan(fixed, test::rules_dir());
  const auto b = run_plan(same, test::rules_dir());
  CHECK(a.ending_after_tax == b.ending_after_tax);
  CHECK(a.total == b.total);

  // A negative cash return shrinks the cash account and is not taxable interest.
  Plan loss = fixed;
  loss.returns_by_year[2026] = YearReturns{dec("-0.3"), dec("-0.1"), Decimal{}};
  const auto r = run_plan(loss, test::rules_dir());
  CHECK(r.years[0].investment_return == dec("-0.3"));
  CHECK(r.years[0].cash_interest == Money::dollars(-2000));
  CHECK(r.years[0].household.income.taxable_interest == Money{});
  CHECK(r.years[1].investment_return == dec("0.04"));  // not overridden

  Plan bad = fixed;
  bad.returns_by_year[2026] = YearReturns{dec("-1"), Decimal{}, Decimal{}};
  CHECK_THROWS_WITH(validate_plan(bad), ContainsSubstring("above -1"));
}

TEST_CASE("stress: runs, plan checks and percentiles", "[stress]") {
  const auto h = return_history_from_json(history_doc());
  const auto spec = spec_of("0.6", "0.025");
  std::vector<NamedPlan> plans{{"base", plan_from_json(plan_doc())}};
  auto convert = plan_doc();
  convert["conversions"] = {{"strategy", "fixed"}, {"amounts", {{"2026", "30000"}}}};
  plans.push_back({"convert", plan_from_json(convert)});
  const auto r = run_stress(plans, h, spec, test::rules_dir());
  REQUIRE(r.sequences.size() == 3);
  REQUIRE(r.plans.size() == 2);
  for (std::size_t k = 0; k < r.plans.size(); ++k) {
    const auto& p = r.plans[k];
    for (std::size_t i = 0; i < r.sequences.size(); ++i) {
      // Each run equals a plain run of the plan on that sequence's returns.
      Plan plan = plans[k].plan;
      plan.returns_by_year = sequence_returns(h, spec, r.sequences[i], plan);
      const auto one = run_plan(plan, test::rules_dir());
      CHECK(p.runs[i].ending_after_tax == *one.ending_after_tax);
      CHECK(p.runs[i].total_tax == one.total);
      CHECK(p.runs[i].ending_after_tax_real ==
            divide(divide(*one.ending_after_tax, dec("1.025")), dec("1.025")));
      CHECK(p.runs[i].funded());
    }
  }

  // Too much spending: unfunded from the first year.
  auto broke = plan_doc();
  broke["spending"] = "900000";
  const auto short_run = run_stress({{"broke", plan_from_json(broke)}}, h, spec, test::rules_dir());
  CHECK_FALSE(short_run.plans[0].runs[0].funded());
  CHECK(short_run.plans[0].runs[0].first_unfunded_year == 2026);

  auto no_spending = plan_doc();
  no_spending.erase("spending");
  no_spending.erase("cash_balance");
  no_spending.erase("cash_return");
  CHECK_THROWS_WITH(run_stress({{"a", plan_from_json(no_spending)}}, h, spec, test::rules_dir()),
                    ContainsSubstring("needs spending"));
  auto no_rate = plan_doc();
  no_rate.erase("ending_traditional_tax_rate");
  CHECK_THROWS_WITH(run_stress({{"a", plan_from_json(no_rate)}}, h, spec, test::rules_dir()),
                    ContainsSubstring("ending_traditional_tax_rate"));
  auto longer = plan_doc();
  longer["end_year"] = 2028;
  CHECK_THROWS_WITH(run_stress({plans[0], {"longer", plan_from_json(longer)}}, h, spec, test::rules_dir()),
                    ContainsSubstring("same years"));

  // An error inside a run (here: 13% is not a bracket rate) reaches the caller.
  auto bad_rate = plan_doc();
  bad_rate["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.13"}};
  CHECK_THROWS_WITH(run_stress({{"bad", plan_from_json(bad_rate)}}, h, spec, test::rules_dir()),
                    ContainsSubstring("bracket rate"));

  const std::vector<Money> v{Money::dollars(5), Money::dollars(1), Money::dollars(3), Money::dollars(2),
                             Money::dollars(4)};
  CHECK(percentile(v, 50) == Money::dollars(3));
  CHECK(percentile(v, 10) == Money::dollars(1));
  CHECK(percentile(v, 20) == Money::dollars(1));
  CHECK(percentile(v, 21) == Money::dollars(2));
  CHECK(percentile(v, 90) == Money::dollars(5));
  CHECK(percentile(v, 100) == Money::dollars(5));
  CHECK_THROWS(percentile({}, 50));
  CHECK_THROWS(percentile(v, 0));
}

TEST_CASE("stress: parametric Monte Carlo determinism, monotonicity, zero volatility, and funding rates",
          "[stress][monte-carlo]") {
  const auto plan = plan_from_json(plan_doc());
  const std::vector<NamedPlan> plans{{"base", plan}};

  StressSpec spec;
  spec.method = StressSpec::Method::Parametric;
  spec.inflation = dec("0.025");
  spec.mean_return = dec("0.07");
  spec.stddev_return = dec("0.12");
  spec.runs = 120;
  spec.seed = 42;
  spec.threads = 2;

  // Deterministic reproducibility with fixed seed.
  const auto r1 = run_parametric_monte_carlo(plans, spec, test::rules_dir());
  const auto r2 = run_parametric_monte_carlo(plans, spec, test::rules_dir());
  REQUIRE(r1.sequences.size() == 120);
  REQUIRE(r1.plans.size() == 1);
  REQUIRE(r1.plans[0].bands.size() == 2);
  for (std::size_t i = 0; i < 120; ++i) {
    CHECK(r1.plans[0].runs[i].ending_after_tax == r2.plans[0].runs[i].ending_after_tax);
    CHECK(r1.plans[0].runs[i].ending_after_tax_real == r2.plans[0].runs[i].ending_after_tax_real);
    CHECK(r1.plans[0].runs[i].total_unfunded == r2.plans[0].runs[i].total_unfunded);
  }
  for (std::size_t y = 0; y < r1.plans[0].bands.size(); ++y) {
    const auto& a = r1.plans[0].bands[y];
    const auto& b = r2.plans[0].bands[y];
    CHECK(a.year == b.year);
    CHECK(a.p10 == b.p10);
    CHECK(a.p25 == b.p25);
    CHECK(a.p50 == b.p50);
    CHECK(a.p75 == b.p75);
    CHECK(a.p90 == b.p90);
    CHECK(a.p10_real == b.p10_real);
    CHECK(a.p50_real == b.p50_real);
    CHECK(a.p90_real == b.p90_real);
    // Percentile monotonicity (nominal and real).
    CHECK(a.p10 <= a.p25);
    CHECK(a.p25 <= a.p50);
    CHECK(a.p50 <= a.p75);
    CHECK(a.p75 <= a.p90);
    CHECK(a.p10_real <= a.p25_real);
    CHECK(a.p25_real <= a.p50_real);
    CHECK(a.p50_real <= a.p75_real);
    CHECK(a.p75_real <= a.p90_real);
  }

  // Different seed produces different draws.
  StressSpec diff_seed = spec;
  diff_seed.seed = 43;
  const auto r3 = run_parametric_monte_carlo(plans, diff_seed, test::rules_dir());
  bool any_diff = false;
  for (std::size_t i = 0; i < 120; ++i) {
    if (r1.plans[0].runs[i].ending_after_tax != r3.plans[0].runs[i].ending_after_tax) {
      any_diff = true;
      break;
    }
  }
  CHECK(any_diff);

  // run_stress with Method::Parametric delegates cleanly to run_parametric_monte_carlo.
  const auto h = return_history_from_json(history_doc());
  const auto via_stress = run_stress(plans, h, spec, test::rules_dir());
  CHECK(via_stress.plans[0].bands[0].p50 == r1.plans[0].bands[0].p50);
  CHECK(via_stress.plans[0].bands[1].p50 == r1.plans[0].bands[1].p50);

  // Zero volatility collapses all 5 percentile bands to the exact deterministic path.
  StressSpec det_spec = spec;
  det_spec.stddev_return = Decimal{};
  det_spec.runs = 20;
  const auto r_det = run_parametric_monte_carlo(plans, det_spec, test::rules_dir());
  Plan det_plan = plan;
  det_plan.investment_return = det_spec.mean_return;
  const auto det_res = run_plan(det_plan, test::rules_dir());
  REQUIRE(r_det.plans[0].bands.size() == det_res.years.size());
  for (std::size_t y = 0; y < det_res.years.size(); ++y) {
    const auto& b = r_det.plans[0].bands[y];
    Money expected = det_res.years[y].cash_end + det_res.years[y].brokerage_end;
    for (const auto& p : det_res.years[y].people) expected += p.traditional_end + p.roth_end;
    CHECK(b.p10 == expected);
    CHECK(b.p25 == expected);
    CHECK(b.p50 == expected);
    CHECK(b.p75 == expected);
    CHECK(b.p90 == expected);
    CHECK(b.p10_real == b.p50_real);
    CHECK(b.p50_real == b.p90_real);
  }

  // Funding-success rate: well-funded conservative plan -> 100%, extreme-spending plan -> low/0%.
  auto rich_doc = plan_doc();
  rich_doc["spending"] = "25000";
  const auto rich_res = run_parametric_monte_carlo({{"rich", plan_from_json(rich_doc)}}, spec, test::rules_dir());
  const auto rich_sum = summarize_stress(rich_res);
  CHECK(rich_sum[0].funded == 120);

  auto high_spend = plan_doc();
  high_spend["spending"] = "350000";
  const auto poor_res = run_parametric_monte_carlo({{"high_spend", plan_from_json(high_spend)}}, spec, test::rules_dir());
  const auto poor_sum = summarize_stress(poor_res);
  CHECK(poor_sum[0].funded < 20);

  // Input validation.
  StressSpec bad = spec;
  bad.runs = 0;
  CHECK_THROWS_WITH(parametric_return_paths(bad, 2), ContainsSubstring("at least 1"));
  bad = spec;
  bad.stddev_return = dec("-0.05");
  CHECK_THROWS_WITH(parametric_return_paths(bad, 2), ContainsSubstring("at least 0"));
  bad = spec;
  bad.mean_return = dec("-1.0");
  CHECK_THROWS_WITH(parametric_return_paths(bad, 2), ContainsSubstring("above -1"));
}

TEST_CASE("stress: spending guardrails, the lowest spending and the runs with cuts", "[stress][guardrails]") {
  const auto h = return_history_from_json(history_doc());
  const auto spec = spec_of("0.6", "0.025");
  auto doc = plan_doc();
  doc["spending_guardrails"] = {{"band", "0.01"}, {"adjustment", "0.10"}};
  const std::vector<NamedPlan> plans{{"base", plan_from_json(plan_doc())}, {"guarded", plan_from_json(doc)}};
  const auto r = run_stress(plans, h, spec, test::rules_dir());
  CHECK_FALSE(r.plans[0].guardrails);
  CHECK(r.plans[1].guardrails);
  std::size_t with_cuts = 0;
  std::vector<Money> lowest, lifetime;
  for (std::size_t i = 0; i < r.sequences.size(); ++i) {
    Plan plan = plans[1].plan;
    plan.returns_by_year = sequence_returns(h, spec, r.sequences[i], plan);
    const auto one = run_plan(plan, test::rules_dir());
    const auto& run = r.plans[1].runs[i];
    CHECK(run.spending_cuts == one.spending_cuts);
    if (one.spending_cuts > 0) ++with_cuts;
    // 2027's spending in 2026 dollars against 2026's.
    const Money y1 = divide(one.years[1].spending, dec("1.025"));
    CHECK(run.lowest_spending_real == min(one.years[0].spending, y1));
    CHECK(run.total_spending_real == one.years[0].spending + y1);
    CHECK(run.spending_raises == one.spending_raises);
    lowest.push_back(run.lowest_spending_real);
    lifetime.push_back(run.total_spending_real);
  }
  // 40,000 a year, not growing.
  CHECK(r.plans[1].planned_spending_real == Money::parse("40000") + divide(Money::parse("40000"), dec("1.025")));
  CHECK(with_cuts > 0);  // 2001's stock loss
  const auto summary = summarize_stress(r);
  CHECK_FALSE(summary[0].guardrails);
  CHECK(summary[1].guardrails);
  CHECK(summary[1].runs_with_cuts == with_cuts);
  CHECK(summary[1].lowest_spending_p50 == percentile(lowest, 50));
  CHECK(summary[1].lowest_spending_p10 == percentile(lowest, 10));
  CHECK(summary[1].median_spending_real == percentile(lifetime, 50));
  CHECK(summary[1].planned_spending_real == r.plans[1].planned_spending_real);
}

TEST_CASE("stress: historical inflation", "[stress][inflation]") {
  const auto h = return_history_from_json(history_doc());
  auto spec = spec_of("0.6", "0.025");
  spec.historical_inflation = true;
  const Plan plan = plan_from_json(plan_doc());
  const ReturnSequence seq{"2001-2002", {2001, 2002}};
  // Nominal returns as they were: 60% x -20% + 40% x 6% = -9.6%; cash 1%.
  const auto returns = sequence_returns(h, spec, seq, plan);
  CHECK(returns.at(2026).investment == dec("-0.096"));
  CHECK(returns.at(2026).cash == dec("0.01"));
  CHECK(returns.at(2027).investment == dec("0.142"));  // 0.6 x 25% + 0.4 x -2%
  const auto inflation = sequence_inflation(h, seq, plan);
  CHECK(inflation.at(2026) == dec("0.03"));
  CHECK(inflation.at(2027) == dec("0.01"));

  // Each run is the plan on those returns with that inflation; the ending
  // value in start-year dollars takes out each year's own.
  const auto r = run_stress({{"base", plan}}, h, spec, test::rules_dir());
  REQUIRE(r.sequences.size() == 3);
  for (std::size_t i = 0; i < r.sequences.size(); ++i) {
    Plan p = plan;
    p.returns_by_year = sequence_returns(h, spec, r.sequences[i], p);
    p.inflation_by_year = sequence_inflation(h, r.sequences[i], p);
    const auto one = run_plan(p, test::rules_dir());
    const auto& run = r.plans[0].runs[i];
    CHECK(run.ending_after_tax == *one.ending_after_tax);
    CHECK(run.total_tax == one.total);
  }
  // 2001-2002: divided by 1.03, then by 1.01.
  {
    Plan p = plan;
    p.returns_by_year = sequence_returns(h, spec, r.sequences[1], p);
    p.inflation_by_year = sequence_inflation(h, r.sequences[1], p);
    const auto one = run_plan(p, test::rules_dir());
    CHECK(r.sequences[1].label == "2001-2002");
    CHECK(r.plans[0].runs[1].ending_after_tax_real == divide(divide(*one.ending_after_tax, dec("1.03")), dec("1.01")));
    // The plan assumes no inflation (no spending_growth, no cpi_u), so 2027's
    // spending grows by 2026's 3%.
    CHECK(one.years[1].spending == Money::parse("41200"));
  }
  // Parametric runs have no history to take inflation from.
  auto mc = spec;
  mc.method = StressSpec::Method::Parametric;
  mc.runs = 2;
  CHECK_THROWS_WITH(run_stress({{"base", plan}}, h, mc, test::rules_dir()), ContainsSubstring("historical inflation"));
}

TEST_CASE("stress: a stock share for each account", "[stress][mix]") {
  // Made-up figures.
  const auto h = return_history_from_json(history_doc());
  auto spec = spec_of("0.6", "0.025");
  const auto returns_at = [&](const char* share, const Plan& plan) {
    auto s = spec;
    s.stock_share = dec(share);
    return sequence_returns(h, s, stress_sequences(h, s, 2)[0], plan);
  };
  auto doc = plan_doc();
  const Plan plain = plan_from_json(doc);
  doc["people"][0]["traditional_stock_share"] = "0.2";
  doc["people"][0]["roth_stock_share"] = "1";
  doc["people"][0]["roth_balance"] = "50000";
  doc["brokerage"] = {{"balance", "100000"}, {"basis", "60000"}, {"dividend_yield", "0.02"}, {"stock_share", "0"}};
  const Plan own = plan_from_json(doc);

  // Each account gets what the whole plan gets at that share; the brokerage
  // price is its mix less the dividends.
  const auto mine = returns_at("0.6", own);
  for (int y : {2026, 2027}) {
    const auto& r = mine.at(y);
    CHECK(r.investment == returns_at("0.6", plain).at(y).investment);
    CHECK(r.traditional == std::vector<Decimal>{returns_at("0.2", plain).at(y).investment});
    CHECK(r.roth == std::vector<Decimal>{returns_at("1", plain).at(y).investment});
    CHECK(r.brokerage_price == less(returns_at("0", plain).at(y).investment, dec("0.02")));
    // Without its own share an account has the test's.
    CHECK(returns_at("0.6", plain).at(y).traditional == std::vector<Decimal>{r.investment});
  }

  // The run grows each account at its own return.
  Plan run_with = own;
  run_with.returns_by_year = mine;
  const auto result = run_plan(run_with, test::rules_dir());
  const auto& person = result.years[0].people[0];
  const Money roth_before = Money::dollars(50000) + person.conversion - person.roth_withdrawal;
  CHECK(person.roth_end == roth_before + multiply(roth_before, mine.at(2026).roth[0]));
  const Money trad_before = own.people[0].traditional_balance - person.withdrawal - person.conversion;
  CHECK(person.traditional_end == trad_before + multiply(trad_before, mine.at(2026).traditional[0]));

  // Giving every account the test's share changes nothing.
  auto same = doc;
  same["people"][0]["traditional_stock_share"] = "0.6";
  same["people"][0]["roth_stock_share"] = "0.6";
  same["brokerage"]["stock_share"] = "0.6";
  auto unset = doc;
  unset["people"][0].erase("traditional_stock_share");
  unset["people"][0]["roth_stock_share"] = nullptr;
  unset["brokerage"].erase("stock_share");
  for (const bool historical : {false, true}) {
    spec.historical_inflation = historical;
    const auto r = run_stress({{"same", plan_from_json(same)}, {"unset", plan_from_json(unset)}, {"own", own}}, h, spec,
                              test::rules_dir());
    for (std::size_t i = 0; i < r.sequences.size(); ++i) {
      CHECK(r.plans[0].runs[i].ending_after_tax == r.plans[1].runs[i].ending_after_tax);
      CHECK(r.plans[2].runs[i].ending_after_tax != r.plans[1].runs[i].ending_after_tax);
    }
    CHECK(r.plans[1].own_stock_shares.empty());
    CHECK_FALSE(r.plans[1].stocks_at_start);
    // 400000 x 20% + 50000 x 100%, of 570000 with the cash and brokerage.
    CHECK(r.plans[2].stocks_at_start == dec("0.228"));
    CHECK(r.plans[2].stocks_at_end);
    CHECK(r.plans[2].own_stock_shares ==
          own.people[0].name + "'s traditional 20%, " + own.people[0].name + "'s Roth 100%, brokerage 0%");
  }

  const auto& last = result.years.back();
  const auto& end = last.people[0];
  const std::int64_t in_stocks = end.traditional_end.cents() * 2 + end.roth_end.cents() * 10;  // tenths
  const std::int64_t all = (end.traditional_end + end.roth_end + last.brokerage_end + last.cash_end).cents();
  spec.historical_inflation = false;
  const auto first = run_stress({{"own", own}}, h, spec, test::rules_dir()).plans[0].runs[0].stocks_at_end;
  REQUIRE(first);
  CHECK(*first == Decimal::from_units((in_stocks * 100 + all / 2) / all, 3));

  // A plan run without market returns does not use them.
  CHECK(run_plan(plan_from_json(same), test::rules_dir()).ending_after_tax ==
        run_plan(own, test::rules_dir()).ending_after_tax);

  for (const char* bad : {"-0.1", "1.01"}) {
    auto b = doc;
    b["people"][0]["roth_stock_share"] = bad;
    CHECK_THROWS_WITH(plan_from_json(b), ContainsSubstring("roth_stock_share: from 0 to 1"));
    b = doc;
    b["brokerage"]["stock_share"] = bad;
    CHECK_THROWS_WITH(plan_from_json(b), ContainsSubstring("brokerage.stock_share: from 0 to 1"));
  }
  Plan wrong = own;
  wrong.returns_by_year = mine;
  wrong.returns_by_year[2026].roth.push_back(dec("0.1"));
  CHECK_THROWS_WITH(validate_plan(wrong), ContainsSubstring("one return for each account"));
}

TEST_CASE("stress: brokerage buckets each take their own yield and stock share", "[stress][mix]") {
  const auto h = return_history_from_json(history_doc());
  const auto spec = spec_of("0.6", "0.025");
  auto doc = plan_doc();
  doc["brokerage_buckets"] = nlohmann::json::array(
      {{{"name", "growth"}, {"balance", "50000"}, {"dividend_yield", "0.01"}, {"stock_share", "1"}},
       {{"name", "income"}, {"balance", "50000"}, {"dividend_yield", "0.04"}},
       {{"name", "bills"}, {"balance", "20000"}, {"dividend_yield", "0.03"}, {"tax_treatment", "treasury"},
        {"price_return", "0.001"}}});
  const Plan plan = plan_from_json(doc);
  const auto r = sequence_returns(h, spec, stress_sequences(h, spec, 2)[0], plan).at(2026);
  auto all_stocks = spec;
  all_stocks.stock_share = dec("1");
  const auto s = sequence_returns(h, all_stocks, stress_sequences(h, spec, 2)[0], plan).at(2026);
  REQUIRE(r.brokerage_buckets.size() == 3);
  CHECK(r.brokerage_buckets[0] == less(s.investment, dec("0.01")));
  CHECK(r.brokerage_buckets[1] == less(r.investment, dec("0.04")));
  CHECK(r.brokerage_buckets[2] == dec("0.001"));
  // Parametric: one return for all, less each bucket's own yield.
  const auto p = parametric_returns({dec("0.07"), dec("0.07")}, plan).at(2026);
  CHECK(p.brokerage_buckets[0] == dec("0.06"));
  CHECK(p.brokerage_buckets[1] == dec("0.03"));
  CHECK(p.traditional.empty());

  doc["brokerage_buckets"][2]["stock_share"] = "0.5";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("stock_share: only for taxable_equity"));
}

TEST_CASE("stress: guardrails compare with the accounts' own returns under historical inflation", "[stress][mix]") {
  // Returns that are the plan's own, in a year at the assumed inflation,
  // leave spending alone when the accounts' rates differ from investment_return.
  auto doc = plan_doc();
  doc["investment_return"] = "0.02";
  doc["people"][0]["traditional_return"] = "0.09";
  doc["people"][0]["roth_return"] = "0.09";
  doc["inflation"] = "0.025";
  doc["spending_guardrails"] = {{"band", "0.02"}};
  Plan p = plan_from_json(doc);
  for (int y = p.start_year; y <= p.end_year; ++y) {
    p.inflation_by_year[y] = dec("0.025");
    YearReturns r{dec("0.02"), p.cash_return, Decimal{}};
    r.traditional = {dec("0.09")};
    r.roth = {dec("0.09")};
    p.returns_by_year[y] = r;
  }
  const auto r = run_plan(p, test::rules_dir());
  CHECK(r.spending_cuts == 0);
  CHECK(r.spending_raises == 0);
}

TEST_CASE("stress settings: read from a plan file and written back", "[stress][settings]") {
  const auto defaults = stress_settings_from_json(nlohmann::json::object());
  CHECK(defaults.stock_share == dec("0.6"));
  CHECK(defaults.fee.is_zero());
  CHECK(defaults.method == StressSpec::Method::Historical);
  CHECK(defaults.runs == 1000);

  const auto doc = nlohmann::json::parse(R"({"stocks": "0.45", "fees": "0.0075", "method": "parametric",
    "historical_inflation": true, "runs": 250, "seed": 9, "mean_return": "0.065", "volatility": "0.1"})");
  const auto spec = stress_settings_from_json(doc);
  CHECK(spec.stock_share == dec("0.45"));
  CHECK(spec.fee == dec("0.0075"));
  CHECK(spec.method == StressSpec::Method::Parametric);
  CHECK(spec.historical_inflation);
  CHECK(spec.runs == 250);
  CHECK(spec.seed == 9);
  CHECK(spec.mean_return == dec("0.065"));
  CHECK(spec.stddev_return == dec("0.1"));
  CHECK(stress_settings_to_json(spec) == doc);

  auto padded = defaults;
  padded.stock_share = dec("0.70");
  padded.mean_return = dec("0.0700");
  padded.fee = dec("0.0000");
  const auto written = stress_settings_to_json(padded);
  CHECK(written["stocks"] == "0.7");
  CHECK(written["mean_return"] == "0.07");
  CHECK(written["fees"] == "0");
}

TEST_CASE("stress settings: mistakes are refused by name", "[stress][settings]") {
  for (const char* bad : {R"({"stocks": "1.01"})", R"({"stocks": 0.6})", R"({"fees": "0.11"})", R"({"fees": "-0.01"})",
                          R"({"method": "random"})", R"({"method": 1})", R"({"historical_inflation": "yes"})",
                          R"({"runs": 9})", R"({"runs": 100001})", R"({"runs": 20.5})", R"({"seed": 0})",
                          R"({"seed": 18446744073709551615})", R"({"mean_return": "0.31"})", R"({"volatility": "-0.1"})",
                          R"({"fee": "0.01"})", R"([])"}) {
    CAPTURE(bad);
    auto doc = plan_doc();
    doc["stress_test"] = nlohmann::json::parse(bad);
    CHECK_THROWS_WITH(plans_from_json(doc), ContainsSubstring("stress_test"));
  }
}

TEST_CASE("stress settings: belong to the file and change no figures", "[stress][settings]") {
  auto doc = plan_doc();
  doc["variants"] = nlohmann::json::parse(R"([{"name": "less", "patch": {"spending": "30000"}}])");
  const auto before = plans_from_json(doc);
  doc["stress_test"] = {{"stocks", "0.4"}, {"fees", "0.01"}};
  const auto after = plans_from_json(doc);
  for (std::size_t i = 0; i < before.size(); ++i) {
    CHECK(run_plan(before[i].plan, test::rules_dir()).ending_after_tax ==
          run_plan(after[i].plan, test::rules_dir()).ending_after_tax);
  }
  // They stay with the file when a variant becomes the base plan.
  const auto swapped = with_variant_as_base(doc, 0);
  CHECK(swapped["stress_test"] == doc["stress_test"]);
  CHECK_FALSE(swapped["variants"][0]["patch"].contains("stress_test"));
  // One variant can't have its own.
  doc["variants"][0]["patch"]["stress_test"] = {{"stocks", "0.4"}};
  CHECK_THROWS_WITH(plans_from_json(doc), ContainsSubstring("whole file"));
}
