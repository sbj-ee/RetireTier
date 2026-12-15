// Golden multi-year plan: the engine against an independent reference.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "../test_support.hpp"
#include "tierline/plan.hpp"

using namespace tierline;

TEST_CASE("plan: Wisconsin couple 2026-2028, fill 12% within IRMAA tier 0", "[golden][plan]") {
  const auto doc = test::read_json(test::source_dir() / "tests/golden/plan/wisconsin-couple-2026-2028.json");
  const Plan plan = plan_from_json(doc["plan"]);
  Trace trace;
  const PlanResult r = run_plan(plan, test::rules_dir(), &trace);
  const auto m = [](const nlohmann::json& j) { return Money::parse(j.get<std::string>()); };
  const auto& expected = doc["expected"]["years"];
  REQUIRE(r.years.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto& e = expected[i];
    const PlanYear& y = r.years[i];
    INFO("year " << y.year);
    REQUIRE(y.year == e["year"].get<int>());
    for (std::size_t p = 0; p < y.people.size(); ++p) {
      const auto& py = y.people[p];
      INFO(py.name);
      CHECK(py.social_security == m(e["ss"][py.name]));
      CHECK(py.rmd == m(e["rmd"][py.name]));
      CHECK(py.withdrawal == py.rmd);
      CHECK(py.conversion == m(e["conversion_from"][py.name]));
      CHECK(py.traditional_end == m(e["traditional_end"][py.name]));
      CHECK(py.roth_end == m(e["roth_end"][py.name]));
    }
    CHECK(y.household.income.roth_conversions == m(e["conversion"]));
    CHECK(y.federal.taxable_social_security == m(e["taxable_ss"]));
    CHECK(y.federal.agi == m(e["agi"]));
    CHECK(y.federal.taxable_income == m(e["federal_taxable_income"]));
    CHECK(y.federal.federal_income_tax == m(e["federal_tax"]));
    CHECK(y.federal.irmaa_magi == m(e["irmaa_magi"]));
    REQUIRE(y.state);
    CHECK(y.state->wisconsin_income == m(e["wi_income"]));
    CHECK(y.state->standard_deduction == m(e["wi_standard_deduction"]));
    CHECK(y.state->tax == m(e["wi_tax"]));
    for (const auto& py : y.people) {
      REQUIRE(py.irmaa.computed());
      CHECK(py.irmaa.year().tier == e["irmaa_tier"].get<int>());
    }
    CHECK(y.irmaa_surcharge == m(e["irmaa_surcharge"]));
    CHECK_FALSE(y.irmaa_unknown);
    CHECK(y.total_tax == m(e["total_tax"]));
    CHECK(y.conversion_stopped_by == "bracket");
  }
  CHECK(r.total == m(doc["expected"]["total_tax"]));
  CHECK(r.years[0].federal_rules == "published");
  CHECK(r.years[2].federal_rules == "projected from 2027");
  CHECK(r.years[1].ss_cola_published);
  CHECK_FALSE(r.years[2].ss_cola_published);
  CHECK(r.any_projected_rules);
  CHECK(trace.any_projected());
}
