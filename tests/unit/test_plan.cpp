#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <stdexcept>
#include <string>

#include "../test_support.hpp"
#include "tierline/plan.hpp"

using namespace tierline;
using Catch::Matchers::ContainsSubstring;

namespace {

// A single 75-year-old in 2026, $400,000 traditional, $30,000 Social Security.
nlohmann::json single_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2027, "filing_status": "single",
    "people": [{"name": "Sam", "birth_date": "1951-06-01", "traditional_balance": "400000",
                "social_security_annual": "30000", "social_security_start_year": 2016}],
    "recurring_income": {"taxable_interest": "1000"},
    "magi_history": {"2024": {"magi": "50000", "filing_status": "single"},
                     "2025": {"magi": "50000", "filing_status": "single"}},
    "investment_return": "0.04", "ss_cola": "0.02"
  })");
}

PlanResult run(const nlohmann::json& doc) { return run_plan(plan_from_json(doc), test::rules_dir()); }

}  // namespace

TEST_CASE("plan: RMDs, planned withdrawals and balances", "[plan]") {
  auto doc = single_doc();
  doc["people"][0]["planned_withdrawals"] = {{"2026", "10000"}, {"2027", "40000"}};
  const auto r = run(doc);
  const auto& y26 = r.years[0].people[0];
  // Age 75 in 2026: divisor 24.6. 400,000 / 24.6 = 16,260.16 > planned 10,000.
  CHECK(y26.age == 75);
  CHECK(y26.rmd == Money::parse("16260.16"));
  CHECK(y26.withdrawal == y26.rmd);
  CHECK(y26.traditional_end == Money::parse("399089.43"));  // (400,000 - 16,260.16) x 1.04
  const auto& y27 = r.years[1].people[0];
  // 399,089.43 / 23.7 (age 76) = 16,839.22; the planned 40,000 is larger.
  CHECK(y27.rmd == Money::parse("16839.22"));
  CHECK(y27.withdrawal == Money::dollars(40000));
  CHECK(r.years[1].household.income.ira_distributions == Money::dollars(40000));
  // Social Security: 2027 uses the published COLA (3.6%), not the assumed 2%.
  CHECK(r.years[1].ss_cola_published);
  CHECK(y27.social_security == Money::dollars(31080));
  CHECK(r.ending_traditional == y27.traditional_end);
  CHECK(r.total == r.total_federal + r.total_state + r.total_irmaa);
}

TEST_CASE("plan: fixed conversions are capped by what is left after withdrawals", "[plan]") {
  auto doc = single_doc();
  doc["conversions"] = {{"strategy", "fixed"}, {"amounts", {{"2026", "50000"}, {"2027", "999999"}}}};
  const auto r = run(doc);
  CHECK(r.years[0].people[0].conversion == Money::dollars(50000));
  CHECK(r.years[0].people[0].roth_end == Money::dollars(52000));
  const auto& y27 = r.years[1].people[0];
  CHECK(y27.conversion == y27.traditional_start - y27.withdrawal);
  CHECK(y27.traditional_end == Money{});
  CHECK(r.ending_traditional == Money{});
}

TEST_CASE("plan: fill the bracket, or stop at the IRMAA ceiling", "[plan]") {
  auto doc = single_doc();
  doc["end_year"] = 2026;
  doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.22"}};
  auto r = run(doc);
  const auto top22 = Money::dollars(105700);  // 2026 single: 24% starts at 105,700
  CHECK(r.years[0].federal.taxable_income <= top22);
  CHECK(r.years[0].federal.taxable_income > top22 - Money::dollars(2));  // whole-dollar search
  CHECK(r.years[0].conversion_limit_rate == Decimal::parse("0.22"));
  CHECK_FALSE(r.years[0].irmaa_magi_cap);
  CHECK(r.years[0].conversion_stopped_by == "bracket");

  // Same, but IRMAA tier 0 for 2028 (2027 table at constant dollars: 112,000
  // single, inclusive) binds first.
  doc["conversions"]["max_irmaa_tier"] = 0;
  r = run(doc);
  REQUIRE(r.years[0].irmaa_magi_cap);
  CHECK(*r.years[0].irmaa_magi_cap == Money::dollars(112000));
  CHECK(r.years[0].federal.irmaa_magi <= Money::dollars(112000));
  CHECK(r.years[0].federal.irmaa_magi > Money::dollars(111998));
  CHECK(r.years[0].federal.taxable_income < top22);
  CHECK(r.years[0].conversion_stopped_by == "irmaa");

  // The top bracket has no ceiling: everything converts.
  doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.37"}};
  r = run(doc);
  const auto& p = r.years[0].people[0];
  CHECK(p.conversion == p.traditional_start - p.withdrawal);
  CHECK(r.years[0].conversion_stopped_by == "balance");

  doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.23"}};
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("not a 2026 federal bracket rate"));
}

TEST_CASE("plan: conversion window", "[plan]") {
  auto doc = single_doc();
  doc["end_year"] = 2028;
  doc["conversions"] = {{"strategy", "fixed"},
                        {"amounts", {{"2026", "1000"}, {"2027", "1000"}, {"2028", "1000"}}},
                        {"first_year", 2027},
                        {"last_year", 2027}};
  const auto r = run(doc);
  CHECK(r.years[0].people[0].conversion == Money{});
  CHECK(r.years[1].people[0].conversion == Money::dollars(1000));
  CHECK(r.years[2].people[0].conversion == Money{});
}

TEST_CASE("plan: IRMAA with no MAGI on record is unknown, not zero", "[plan]") {
  auto doc = single_doc();
  doc.erase("magi_history");
  const auto r = run(doc);
  CHECK(r.years[0].irmaa_unknown);  // 2026 needs 2024 (or 2023)
  CHECK(r.years[0].people[0].irmaa.status == IrmaaStatus::MissingMagi);
  CHECK(r.years[1].irmaa_unknown);  // 2027 needs 2025, or falls back to 2024
  CHECK(r.irmaa_unknown);

  doc = single_doc();
  doc["end_year"] = 2028;
  const auto known = run(doc);
  CHECK_FALSE(known.irmaa_unknown);
  // 2028 is set by the plan's own 2026 MAGI.
  CHECK(known.years[2].people[0].irmaa.year().lookback_tax_year == 2026);
}

TEST_CASE("plan: a 1959 birth needs an explicit RMD applicable age", "[plan]") {
  auto doc = single_doc();
  doc["people"][0]["birth_date"] = "1959-04-01";
  doc["end_year"] = 2033;
  CHECK_THROWS_WITH(run(doc), ContainsSubstring("rmd_applicable_age"));
  doc["people"][0]["rmd_applicable_age"] = 73;
  const auto r = run(doc);
  CHECK(r.years[5].year == 2031);
  CHECK(r.years[5].people[0].rmd == Money{});  // 72
  CHECK(r.years[6].people[0].rmd > Money{});   // 73 in 2032
}

TEST_CASE("plan: Wisconsin state tax each year", "[plan][wisconsin]") {
  auto doc = single_doc();
  doc["state"] = "us-wi";
  const auto r = run(doc);
  REQUIRE(r.years[0].state);
  CHECK(r.years[0].state_rules == "published");
  CHECK(r.years[1].state_rules == "projected from 2026");
  CHECK(r.years[0].state->subtraction_retirement == r.years[0].people[0].withdrawal);  // under 24,000
  CHECK(r.total_state == r.years[0].state->tax + r.years[1].state->tax);
}

TEST_CASE("plan: invalid plans are rejected with the field", "[plan]") {
  auto doc = single_doc();
  doc["recurring_income"]["ira_distributions"] = "5";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("unknown field \"ira_distributions\""));

  doc = single_doc();
  doc["filing_status"] = "mfj";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("joint plan needs two people"));

  doc = single_doc();
  doc["conversions"] = {{"strategy", "sometimes"}};
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("expected none, fixed or fill_bracket"));

  doc = single_doc();
  doc["people"][0]["traditional_balance"] = 5;
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("amounts are strings"));

  doc = single_doc();
  doc["people"][0].erase("social_security_start_year");
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("social_security_start_year is required"));

  doc = single_doc();
  doc["end_year"] = 2025;
  CHECK_THROWS_AS(plan_from_json(doc), std::invalid_argument);

  doc = single_doc();
  doc["state"] = "us-mn";
  CHECK_THROWS_WITH(plan_from_json(doc), ContainsSubstring("only us-wi"));

  Plan p = plan_from_json(single_doc());
  p.recurring.roth_conversions = Money::dollars(1);
  CHECK_THROWS_WITH(validate_plan(p), ContainsSubstring("the plan computes those"));
}
