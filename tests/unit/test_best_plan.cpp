#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "../test_support.hpp"
#include "retiretier/best_plan.hpp"
#include "retiretier/best_plan_report.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {

// Made up, and short, so every combination can be tried.
nlohmann::json couple() {
  return nlohmann::json::parse(R"({
    "name": "Ours", "start_year": 2026, "end_year": 2040, "filing_status": "mfj",
    "people": [
      {"name": "Pat", "birth_date": "1962-04-15", "traditional_balance": "900000",
       "social_security_pia": "3000", "social_security_claim_age": "67"},
      {"name": "Lee", "birth_date": "1964-09-20", "roth_balance": "60000",
       "social_security_pia": "1200", "social_security_claim_age": "67"}],
    "magi_history": {"2024": {"magi": "120000", "filing_status": "mfj"},
                     "2025": {"magi": "120000", "filing_status": "mfj"}},
    "conversions": {"strategy": "fixed", "amounts": {"2027": "10000"}, "last_year": 2036},
    "investment_return": "0.05", "ss_cola": "0.025", "spending": "70000", "cash_balance": "150000",
    "ending_traditional_tax_rate": "0.22"
  })");
}

// Shorter, with only Lee's age to choose: quicker where that's enough.
nlohmann::json one_to_claim() {
  auto doc = couple();
  doc["end_year"] = 2034;
  doc["people"][0]["birth_date"] = "1958-04-15";
  doc["people"][0]["social_security_claim_age"] = "65";
  return doc;
}

BestPlanSpec small() {
  BestPlanSpec spec;
  spec.strategies.fill_rates = {std::nullopt, Decimal::parse("0.12"), Decimal::parse("0.22")};
  spec.strategies.irmaa_tiers = {std::nullopt, 0};
  spec.strategies.limit_withdrawals = {false};
  return spec;
}

}  // namespace

TEST_CASE("best plan: ages and strategies together", "[best_plan]") {
  RulesCache cache(test::rules_dir());
  const Plan plan = plan_from_json(couple());
  BestPlanSpec spec = small();
  std::atomic<std::size_t> done{0};
  spec.done = &done;
  const auto r = find_best_plan(plan, spec, cache);
  CHECK(r.tried_all);
  CHECK(done == r.tried);
  CHECK(r.improves);
  CHECK_FALSE(r.assumed_tax_rate);

  // Nothing beats it, among every pair of ages with every strategy.
  Money top;
  for (int a = 62; a <= 70; a += 2) {
    for (int b = 62; b <= 70; b += 2) {
      Plan p = plan;
      p.people[0].social_security_claim_age = AgeYM{a, 0};
      p.people[1].social_security_claim_age = AgeYM{b, 0};
      top = std::max(top, search_strategies(p, spec.strategies, cache).runs.front().value);
    }
  }
  CHECK(r.best.measures.value >= top);
  CHECK(r.best.measures.value == *r.best_result.ending_after_tax);
  // At least as good as the best of each on its own.
  CHECK(r.best.measures.value >= search_strategies(plan, spec.strategies, cache).runs.front().value);

  // Its value at the plan's end is its value, and lives differ.
  REQUIRE(r.best.horizons.size() == 4);
  CHECK(r.best.horizons[0].year == 2030);
  CHECK(r.best.horizons[2].year == 2040);
  CHECK(r.best.horizons[2].value == r.best.measures.value);
  CHECK(r.best.horizons[3].year == 2045);
  CHECK(r.as_written.horizons[2].value == r.as_written.measures.value);

  // Alternatives differ and come after.
  REQUIRE(r.alternatives.size() == 2);
  for (const auto& a : r.alternatives) CHECK_FALSE(ranks_ahead(a.measures, r.best.measures));

  // A smaller search from the same start finds a plan nearly as good.
  spec.done = nullptr;
  spec.try_all = 1;
  const auto quick = find_best_plan(plan, spec, cache);
  CHECK_FALSE(quick.tried_all);
  CHECK(quick.tried < r.tried);
  CHECK(quick.best.measures.value == r.best.measures.value);

  // The same on one thread.
  spec.threads = 1;
  const auto one = find_best_plan(plan, spec, cache);
  CHECK(one.best.measures.value == quick.best.measures.value);
  CHECK(one.tried == quick.tried);
}

TEST_CASE("best plan: a variant with the choice runs the same", "[best_plan]") {
  RulesCache cache(test::rules_dir());
  const auto doc = couple();
  const auto r = find_best_plan(plan_from_json(doc), small(), cache);
  auto with = doc;
  with["variants"] = {{{"name", "Best"}, {"patch", choice_patch(doc, r.best.choice)}}};
  const auto plans = plans_from_json(with);
  const PlanResult v = run_plan(plans[1].plan, cache);
  CHECK(v.ending_after_tax == r.best_result.ending_after_tax);
  CHECK(v.total == r.best_result.total);
  // The base is as it was.
  CHECK(run_plan(plans[0].plan, cache).total == run_plan(plan_from_json(doc), cache).total);

  // Each kind of choice, against applying it.
  PlanChoice c;
  c.strategy.fill_rate = Decimal::parse("0.12");
  c.strategy.window = {"until RMDs", 2027, 2033};
  c.strategy.max_irmaa_tier = 1;
  c.strategy.limit_withdrawals = true;
  c.strategy.withdrawal_order = WithdrawalOrder::TraditionalFirst;
  c.claim_ages = {{70, 0}, {62, 6}};
  for (bool convert : {true, false}) {
    if (!convert) c.strategy.fill_rate = std::nullopt;
    auto patched = doc;
    patched.merge_patch(choice_patch(doc, c));
    CHECK(run_plan(plan_from_json(patched), cache).total == run_plan(apply_choice(plan_from_json(doc), c), cache).total);
  }
}

TEST_CASE("best plan: ages alone as a variant", "[best_plan]") {
  // Only the people change: the conversions stay as the plan has them.
  const auto doc = couple();
  const auto patch = ages_patch(doc, {{70, 0}, {62, 6}}, std::nullopt);
  CHECK(patch.size() == 1);
  auto patched = doc;
  patched.merge_patch(patch);
  auto expected = doc;
  expected["people"][0]["social_security_claim_age"] = "70";
  expected["people"][1]["social_security_claim_age"] = "62y6m";
  CHECK(patched == expected);
  // The plan's own ages change nothing.
  CHECK(ages_patch(doc, {{67, 0}, {67, 0}}, std::nullopt).empty());

  const auto widow = test::read_json(test::source_dir() / "docs/example-widowed.json");
  patched = widow;
  patched.merge_patch(ages_patch(widow, {{66, 0}}, AgeYM{63, 0}));
  expected = widow;
  expected["people"][0]["social_security_claim_age"] = "66";
  expected["people"][0]["survivor_benefit_age"] = "63";
  CHECK(patched == expected);
}

TEST_CASE("best plan: what stays as it is", "[best_plan]") {
  RulesCache cache(test::rules_dir());
  // Benefits by the year, and one already claimed, aren't changed.
  auto doc = couple();
  for (auto& p : doc["people"]) {
    p.erase("social_security_pia");
    p.erase("social_security_claim_age");
  }
  CHECK(find_best_plan(plan_from_json(doc), small(), cache).best.choice.claim_ages.empty());

  doc = one_to_claim();
  const auto r = find_best_plan(plan_from_json(doc), small(), cache);
  CHECK(r.best.choice.claim_ages[0] == AgeYM{65, 0});

  // Without a tax rate on what's left, one is assumed and said.
  doc.erase("ending_traditional_tax_rate");
  CHECK(find_best_plan(plan_from_json(doc), small(), cache).assumed_tax_rate == Decimal::parse("0.22"));

  // Stopped.
  BestPlanSpec spec = small();
  const std::atomic<bool> stop{true};
  spec.cancel = &stop;
  CHECK_THROWS_AS(find_best_plan(plan_from_json(doc), spec, cache), BestPlanCancelled);
}

TEST_CASE("best plan: a survivor's two benefits", "[best_plan][survivor]") {
  RulesCache cache(test::rules_dir());
  auto doc = test::read_json(test::source_dir() / "docs/example-widowed.json");
  doc["end_year"] = 2036;
  BestPlanSpec spec = small();
  const auto r = find_best_plan(plan_from_json(doc), spec, cache);
  REQUIRE(r.best.choice.survivor_age);
  CHECK(r.improves);
  auto patched = doc;
  patched.merge_patch(choice_patch(doc, r.best.choice));
  CHECK(run_plan(plan_from_json(patched), cache).ending_after_tax == r.best_result.ending_after_tax);
}

TEST_CASE("best plan: in words", "[best_plan][report]") {
  RulesCache cache(test::rules_dir());
  CHECK(dollar_text(Money::parse("1234567.50")) == "$1,234,568");
  CHECK(dollar_text(Money::parse("-999.49")) == "-$999");
  CHECK(dollar_text(Money::parse("-0.20")) == "$0");

  auto doc = couple();
  doc["people"][0]["name"] = "Pat <b>";
  const Plan plan = plan_from_json(doc);
  PlanChoice c;
  c.strategy.fill_rate = Decimal::parse("0.12");
  c.strategy.window = {"until RMDs", 2027, 2033};
  c.strategy.max_irmaa_tier = 0;
  c.strategy.limit_withdrawals = true;
  c.claim_ages = {{70, 0}, {62, 1}};
  const auto steps = choice_steps(plan, c, cache);
  REQUIRE(steps.size() == 4);
  CHECK(steps[0] == "Pat <b> claims Social Security at 70, from April 2032.");
  CHECK(steps[1] == "Lee claims Social Security at 62 and 1 month, from October 2026.");
  CHECK(steps[2] == "Each year from 2027 to 2033, convert traditional money to Roth up to the top of the 12% federal tax "
                    "bracket, staying below the income where Medicare premiums go up (IRMAA).");
  CHECK_THAT(steps[3], ContainsSubstring("using Roth money for the rest"));
  PlanChoice other = c;
  other.claim_ages[0] = {69, 0};
  const auto differs = different_steps(plan, other, c, cache);
  REQUIRE(differs.size() == 1);
  CHECK_THAT(differs[0], ContainsSubstring("at 69"));

  auto short_doc = one_to_claim();
  short_doc["people"][0]["name"] = "Pat <b>";
  const Plan brief = plan_from_json(short_doc);
  const auto r = find_best_plan(brief, small(), cache);
  // Lee is 70 when this plan ends.
  const auto cautions = best_plan_cautions(brief, r);
  REQUIRE(cautions.size() == 1);
  CHECK_THAT(cautions[0], ContainsSubstring("ends when Lee is 70"));

  AccountantSummaryOptions options;
  options.date = "January 2, 2026";
  options.market_check = {"Checked & fine."};
  const std::string html = accountant_summary_html(brief, r, options, cache);
  CHECK_THAT(html, ContainsSubstring("Pat &lt;b&gt;"));
  CHECK_THAT(html, !ContainsSubstring("Pat <b>"));
  CHECK_THAT(html, ContainsSubstring("Checked &amp; fine."));
  CHECK_THAT(html, ContainsSubstring("Form 8606"));
  CHECK_THAT(html, !ContainsSubstring("<script"));
  // What to convert in the first year, as the plan has it.
  Money first;
  for (const auto& p : r.best_result.years.front().people) first += p.conversion;
  CHECK_THAT(html, ContainsSubstring(dollar_text(first)));
}

TEST_CASE("best plan: in past markets", "[best_plan][stress]") {
  RulesCache cache(test::rules_dir());
  const Plan plan = plan_from_json(one_to_claim());
  const auto r = find_best_plan(plan, small(), cache);
  StressSpec spec;
  spec.stock_share = Decimal::parse("0.6");
  spec.inflation = Decimal::parse("0.025");
  const auto history = load_return_history(test::source_dir() / "data/returns/us-annual.json");
  const auto says = market_check(plan, r, history, spec, test::rules_dir());
  REQUIRE(says.size() >= 4);
  CHECK_THAT(says[0], ContainsSubstring("60% in stocks"));
  CHECK_THAT(says[1], ContainsSubstring("covers all the spending in"));
}
