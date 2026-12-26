#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "../test_support.hpp"
#include "retiretier/plan_comparison.hpp"
#include "retiretier/real_dollars.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {

nlohmann::json one() {  // made up
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2032, "filing_status": "single",
    "people": [{"name": "Lee", "birth_date": "1962-03-15", "traditional_balance": "500000", "roth_balance": "50000",
                "social_security_pia": "2000", "social_security_claim_age": "67"}],
    "investment_return": "0.05", "ss_cola": "0.025", "inflation": "0.025", "spending": "40000", "spending_growth": "0.025",
    "cash_balance": "60000", "ending_traditional_tax_rate": "0.22"
  })");
}

ComparedPlan ran(const std::string& label, const nlohmann::json& doc) {
  static RulesCache cache(test::rules_dir());
  const Plan plan = plan_from_json(doc);
  return {label, plan, run_plan(plan, cache)};
}

std::string all(const std::vector<std::string>& lines) {
  std::string out;
  for (const auto& l : lines) out += l + "\n";
  return out;
}

const ComparisonRow& find(const std::vector<ComparisonRow>& rows, const std::string& start) {
  for (const auto& r : rows) {
    if (r.label.starts_with(start)) return r;
  }
  throw std::runtime_error("no row " + start);
}

}  // namespace

TEST_CASE("plan comparison: one choice apart", "[plan_comparison]") {
  auto later = one();
  later["people"][0]["social_security_claim_age"] = "70";
  const std::vector<ComparedPlan> plans{ran("a", one()), ran("b", later)};
  const auto c = compare_plans(plans);
  CHECK(c.first_year == 2026);
  CHECK(c.last_year == 2032);
  CHECK(c.real);
  CHECK(c.after_tax);
  CHECK(c.cautions.empty());
  // Start-year dollars, as the plan's own results have them.
  for (std::size_t i = 0; i < 2; ++i) {
    const auto real = to_start_year_dollars(plans[i].plan, plans[i].result, Decimal::parse("0.025"));
    CHECK(c.left[i] == *after_tax_value(plans[i].plan, real.years.back()));
    CHECK(c.unfunded[i] == real.total_unfunded);
  }
  REQUIRE(c.best);
  CHECK(c.left[*c.best] == std::max(c.left[0], c.left[1]));
  for (const auto& r : c.inputs) CHECK(r.differs == (r.label == "Social Security from"));
  CHECK(find(c.inputs, "Social Security from").cells == std::vector<std::string>{"at 67", "at 70"});
  const std::size_t b = *c.best;
  CHECK(comparison_summary(plans, c).starts_with(plans[b].label + " leaves the most at the end of 2032: $"));
  // The same plan twice: no best.
  CHECK_FALSE(compare_plans({plans[0], plans[0]}).best);
}

TEST_CASE("plan comparison: only the years they share", "[plan_comparison]") {
  auto longer = one();
  longer["end_year"] = 2036;
  const auto a = ran("a", one()), b = ran("b", longer);
  const auto c = compare_plans({a, b});
  CHECK(c.last_year == 2032);
  CHECK(c.left[0] == c.left[1]);  // the same up to there
  CHECK_FALSE(c.best);
  CHECK_THAT(all(c.cautions), ContainsSubstring("2026 to 2032, the years they share"));

  // A year later start: dollars of the later plan's first year for both.
  auto later = one();
  later["start_year"] = 2027;
  const auto d = compare_plans({a, ran("d", later)});
  CHECK(d.first_year == 2027);
  const auto real = to_base_year_dollars(a.plan, a.result, Decimal::parse("0.025"), 2027);
  Money tax;
  for (const auto& y : real.years) {
    if (y.year >= 2027) tax += y.total_tax;
  }
  CHECK(d.left[0] == *after_tax_value(a.plan, real.years.back()));
  CHECK_THAT(all(d.cautions), ContainsSubstring("start 2027 with different savings"));

  later["start_year"] = 2033;
  later["end_year"] = 2040;
  CHECK_THROWS_WITH(compare_plans({a, ran("e", later)}), ContainsSubstring("no year in common"));
  CHECK_THROWS(compare_plans({a}));
}

TEST_CASE("plan comparison: covering the spending comes first", "[plan_comparison]") {
  auto poor = one();
  poor["people"][0]["traditional_balance"] = "20000";
  poor["people"][0]["roth_balance"] = "0";
  auto poorer = poor;
  poorer["cash_balance"] = "20000";
  const std::vector<ComparedPlan> plans{ran("poorer", poorer), ran("a", one()), ran("poor", poor)};
  const auto c = compare_plans(plans);
  REQUIRE(c.unfunded[0] > c.unfunded[2]);
  REQUIRE(c.unfunded[2] > Money{});
  REQUIRE(c.best);
  CHECK(*c.best == 1);
  CHECK_THAT(comparison_summary(plans, c), ContainsSubstring("a covers $"));
  CHECK_THAT(comparison_summary(plans, c), ContainsSubstring("more of its spending than poor, the next best."));
}

TEST_CASE("plan comparison: says when it isn't like for like", "[plan_comparison]") {
  auto other = one();
  other["spending"] = "30000";
  auto c = compare_plans({ran("a", one()), ran("b", other)});
  CHECK_FALSE(c.best);  // more left, but less spent
  CHECK(comparison_summary({ran("a", one()), ran("b", other)}, c) == "No plan is clearly ahead.");
  CHECK_THAT(all(c.cautions), ContainsSubstring("spend different amounts"));

  other = one();
  other["investment_return"] = "0.06";
  other["ending_traditional_tax_rate"] = "0.12";
  c = compare_plans({ran("a", one()), ran("b", other)});
  CHECK_THAT(all(c.cautions), ContainsSubstring("different returns or inflation"));
  CHECK_THAT(all(c.cautions), ContainsSubstring("different tax rates on what is left"));

  // Without a rate or inflation in one, neither is used for the other.
  other = one();
  other.erase("ending_traditional_tax_rate");
  other.erase("inflation");
  const auto a = ran("a", one());
  c = compare_plans({a, ran("b", other)});
  CHECK_FALSE(c.real);
  CHECK_FALSE(c.after_tax);
  CHECK(c.left[0] == a.result.ending_traditional + a.result.ending_roth + a.result.ending_cash + a.result.ending_brokerage);
  CHECK_THAT(all(c.cautions), ContainsSubstring("dollars of each year"));
  CHECK_THAT(all(c.cautions), ContainsSubstring("traditional money counts in full"));
}
