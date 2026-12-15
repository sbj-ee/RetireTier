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
