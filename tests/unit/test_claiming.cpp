#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "../test_support.hpp"
#include "retiretier/claiming.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {
nlohmann::json couple() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2050, "filing_status": "mfj",
    "people": [
      {"name": "Pat", "birth_date": "1962-04-15", "traditional_balance": "700000", "roth_balance": "50000",
       "social_security_pia": "3200", "social_security_claim_age": "67", "death_date": "2041-06-01"},
      {"name": "Lee", "birth_date": "1964-09-20", "traditional_balance": "250000",
       "social_security_pia": "1100", "social_security_claim_age": "67"}],
    "magi_history": {"2024": {"magi": "140000", "filing_status": "mfj"},
                     "2025": {"magi": "140000", "filing_status": "mfj"}},
    "investment_return": "0.05", "ss_cola": "0.025",
    "spending": "90000", "cash_balance": "50000", "cash_return": "0.03",
    "ending_traditional_tax_rate": "0.22"
  })");
}
}  // namespace

TEST_CASE("claiming: every combination, measured at each horizon", "[claiming]") {
  const Plan plan = plan_from_json(couple());
  RulesCache cache(test::rules_dir());
  ClaimingSpec spec;
  spec.ages = {{{62, 0}, {67, 0}, {70, 0}}, {{62, 0}, {70, 0}}};
  spec.horizons = {2050, 2036};
  const auto r = compare_claiming(plan, spec, cache);
  REQUIRE(r.runs.size() == 6);
  CHECK(r.after_tax);
  CHECK(r.horizons == std::vector<int>{2050, 2036});
  CHECK(r.runs[0].ages == std::vector<AgeYM>{{62, 0}, {62, 0}});
  CHECK(r.runs[1].ages == std::vector<AgeYM>{{62, 0}, {70, 0}});
  CHECK(r.runs[5].ages == std::vector<AgeYM>{{70, 0}, {70, 0}});

  // A horizon's figures equal ending the plan there.
  for (const auto& run : r.runs) {
    for (std::size_t h = 0; h < r.horizons.size(); ++h) {
      Plan p = plan;
      p.end_year = r.horizons[h];
      for (std::size_t i = 0; i < 2; ++i) p.people[i].social_security_claim_age = run.ages[i];
      const PlanResult direct = run_plan(p, cache);
      INFO(run.ages[0].to_string() << "/" << run.ages[1].to_string() << " to " << r.horizons[h]);
      CHECK(run.value[h] == *direct.ending_after_tax);
      CHECK(run.tax[h] == direct.total);
      CHECK(run.unfunded[h] == direct.total_unfunded);
      Money ss;
      for (const auto& y : direct.years) {
        for (const auto& py : y.people) ss += py.social_security;
      }
      CHECK(run.social_security[h] == ss);
    }
  }
  // Waiting pays more Social Security over a long life.
  CHECK(r.runs[5].social_security[0] > r.runs[0].social_security[0]);

  // The same result on one thread.
  spec.threads = 1;
  const auto one = compare_claiming(plan, spec, cache);
  for (std::size_t k = 0; k < r.runs.size(); ++k) CHECK(one.runs[k].value == r.runs[k].value);
}

namespace {
// Made up: Lee, 61 and 10 months when the plan starts, was widowed in 2024.
nlohmann::json widowed() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2045, "filing_status": "single",
    "people": [{"name": "Lee", "birth_date": "1964-03-15", "traditional_balance": "300000",
      "social_security_pia": "2000", "social_security_claim_age": "70", "survivor_benefit_age": "63y6m",
      "late_spouse": {"birth_date": "1958-02-10", "death_date": "2024-08-10", "social_security_pia": "2400"}}],
    "investment_return": "0.04", "ss_cola": "0.025", "spending": "42000", "cash_balance": "50000"
  })");
}
}  // namespace

TEST_CASE("claiming: a survivor's own claiming age by survivor age", "[claiming][survivor]") {
  RulesCache cache(test::rules_dir());
  const Plan plan = plan_from_json(widowed());
  ClaimingSpec spec;
  spec.ages = {{{62, 0}, {70, 0}}};
  spec.horizons = {2045, 2035};
  const auto s = compare_survivor_ages(plan, spec, cache);
  REQUIRE(s);
  // From the plan's start to survivor full retirement age, with the plan's own.
  CHECK(s->survivor_ages == std::vector<AgeYM>{{61, 10}, {62, 0}, {63, 0}, {63, 6}, {64, 0}, {65, 0}, {66, 0}, {67, 0}});
  CHECK(s->own_ages == spec.ages[0]);
  CHECK(s->plan_age == AgeYM{63, 6});
  CHECK(s->result.full_retirement_ages == std::vector<AgeYM>{{67, 0}, {67, 0}});
  REQUIRE(s->result.runs.size() == 16);
  for (const auto& run : s->result.runs) {
    for (std::size_t h = 0; h < spec.horizons.size(); ++h) {
      Plan p = plan;
      p.end_year = spec.horizons[h];
      p.people[0].social_security_claim_age = run.ages[0];
      p.people[0].survivor_benefit_age = run.ages[1];
      const PlanResult direct = run_plan(p, cache);
      INFO(run.ages[0].to_string() << "/" << run.ages[1].to_string() << " to " << spec.horizons[h]);
      Money ss;
      for (const auto& y : direct.years) ss += y.people[0].social_security;
      CHECK(run.social_security[h] == ss);
      CHECK(run.tax[h] == direct.total);
      CHECK(run.unfunded[h] == direct.total_unfunded);
    }
  }

  // Given ages: before the first possible month count as that month, once.
  spec.survivor_ages = {{65, 0}, {60, 0}, {60, 2}};
  CHECK(compare_survivor_ages(plan, spec, cache)->survivor_ages == std::vector<AgeYM>{{60, 5}, {65, 0}});
  spec.survivor_ages = {{59, 11}};
  CHECK_THROWS_WITH(compare_survivor_ages(plan, spec, cache), ContainsSubstring("60 or later"));
  spec.survivor_ages = {};

  // Already receiving it when the plan starts, or never widowed: no grid.
  auto doc = widowed();
  doc["people"][0].erase("survivor_benefit_age");
  CHECK_FALSE(compare_survivor_ages(plan_from_json(doc), spec, cache));
  doc["people"][0].erase("late_spouse");
  CHECK_FALSE(compare_survivor_ages(plan_from_json(doc), spec, cache));

  // A death in a couple's plan: Lee is the survivor, Pat's age stays. Pat
  // dies when Lee is 76, past survivor full retirement age: nothing to try.
  auto both = couple();
  spec.ages = {{{62, 0}, {70, 0}}, {{62, 0}, {67, 0}, {70, 0}}};
  CHECK_FALSE(compare_survivor_ages(plan_from_json(both), spec, cache));
  both["people"][0]["death_date"] = "2028-06-01";
  const auto c = compare_survivor_ages(plan_from_json(both), spec, cache);
  REQUIRE(c);
  CHECK(c->person == 1);
  CHECK(c->plan_age == AgeYM{63, 9});
  CHECK(c->survivor_ages == std::vector<AgeYM>{{63, 9}, {64, 0}, {65, 0}, {66, 0}, {67, 0}});
  CHECK(c->result.runs.size() == 15);
}

TEST_CASE("claiming: input checks", "[claiming]") {
  RulesCache cache(test::rules_dir());
  const Plan plan = plan_from_json(couple());
  ClaimingSpec spec;
  spec.ages = {whole_claiming_ages()};
  CHECK_THROWS_WITH(compare_claiming(plan, spec, cache), ContainsSubstring("ages for each person"));
  spec.ages = {whole_claiming_ages(), {}};
  CHECK_THROWS_WITH(compare_claiming(plan, spec, cache), ContainsSubstring("at least one age"));
  spec.ages = {whole_claiming_ages(), {{61, 0}}};
  CHECK_THROWS_WITH(compare_claiming(plan, spec, cache), ContainsSubstring("62 to 70"));
  spec.ages = {whole_claiming_ages(), whole_claiming_ages()};
  spec.horizons = {2051};
  CHECK_THROWS_WITH(compare_claiming(plan, spec, cache), ContainsSubstring("outside 2026-2050"));
  auto doc = couple();
  for (auto& p : doc["people"]) {
    p.erase("social_security_pia");
    p.erase("social_security_claim_age");
  }
  spec.horizons = {};
  CHECK_THROWS_WITH(compare_claiming(plan_from_json(doc), spec, cache), ContainsSubstring("needs social_security_pia"));
  CHECK(whole_claiming_ages().size() == 9);
}
