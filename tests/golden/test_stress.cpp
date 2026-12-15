// Golden stress test: return sequences and plan runs against an independent reference.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "../test_support.hpp"
#include "retiretier/stress.hpp"

using namespace retiretier;

namespace {
Money m(const nlohmann::json& j) { return Money::parse(j.get<std::string>()); }
Decimal d(const nlohmann::json& j) { return Decimal::parse(j.get<std::string>()); }

struct Fixture {
  nlohmann::json doc;
  std::vector<NamedPlan> plans;
  ReturnHistory history;
  StressSpec spec;
};

Fixture load() {
  Fixture f;
  f.doc = test::read_json(test::source_dir() / "tests/golden/stress/brokerage-2026-2028.json");
  const auto plan_doc = test::read_json(test::source_dir() / f.doc["plan_fixture"].get<std::string>());
  Plan plan = plan_from_json(plan_doc["plan"]);
  plan.ending_traditional_tax_rate = d(f.doc["ending_traditional_tax_rate"]);
  f.plans.push_back({"base", plan});
  f.history = load_return_history(test::source_dir() / "data/returns/us-annual.json");
  f.spec.stock_share = d(f.doc["spec"]["stock_share"]);
  f.spec.inflation = d(f.doc["spec"]["inflation"]);
  f.spec.threads = 2;
  return f;
}

void check_run(const StressRun& run, const ReturnSequence& seq, const nlohmann::json& e, const Fixture& f) {
  std::vector<int> years;
  for (const auto& y : e["years"]) years.push_back(y.get<int>());
  REQUIRE(seq.years == years);
  const auto rates = sequence_returns(f.history, f.spec, seq, f.plans[0].plan);
  for (const auto& [year, r] : rates) {
    INFO("plan year " << year);
    const auto& er = e["rates"][std::to_string(year)];
    CHECK(r.investment == d(er[0]));
    CHECK(r.cash == d(er[1]));
    CHECK(r.brokerage_price == d(er[2]));
  }
  CHECK(run.ending_after_tax == m(e["ending_after_tax"]));
  CHECK(run.ending_after_tax_real == m(e["ending_after_tax_real"]));
  CHECK(run.total_tax == m(e["total_tax"]));
  CHECK(run.funded());
}
}  // namespace

TEST_CASE("stress: historical windows on the brokerage plan", "[golden][stress]") {
  const Fixture f = load();
  const StressResult r = run_stress(f.plans, f.history, f.spec, test::rules_dir());
  const auto& expected = f.doc["expected"];
  REQUIRE(r.sequences.size() == expected["historical_count"].get<std::size_t>());
  std::size_t found = 0;
  for (std::size_t i = 0; i < r.sequences.size(); ++i) {
    const auto& label = r.sequences[i].label;
    if (!expected["historical"].contains(label)) continue;
    INFO("window " << label);
    check_run(r.plans[0].runs[i], r.sequences[i], expected["historical"][label], f);
    ++found;
  }
  CHECK(found == expected["historical"].size());
}

TEST_CASE("stress: bootstrap draws and runs on the brokerage plan", "[golden][stress]") {
  Fixture f = load();
  const auto& b = f.doc["expected"]["bootstrap"];
  f.spec.method = StressSpec::Method::Bootstrap;
  f.spec.seed = b["seed"].get<std::uint64_t>();

  // The draws for five runs; the first three runs of those are the same draws.
  f.spec.runs = static_cast<int>(b["years"].size());
  const auto sequences = stress_sequences(f.history, f.spec, 3);
  REQUIRE(sequences.size() == b["years"].size());
  for (std::size_t i = 0; i < sequences.size(); ++i) {
    CHECK(sequences[i].label == "#" + std::to_string(i + 1));
    CHECK(sequences[i].years == b["years"][i].get<std::vector<int>>());
  }

  f.spec.runs = static_cast<int>(b["runs"].size());
  const StressResult r = run_stress(f.plans, f.history, f.spec, test::rules_dir());
  REQUIRE(r.sequences.size() == b["runs"].size());
  for (std::size_t i = 0; i < r.sequences.size(); ++i) {
    INFO("run " << r.sequences[i].label);
    check_run(r.plans[0].runs[i], r.sequences[i], b["runs"][i], f);
  }
}
