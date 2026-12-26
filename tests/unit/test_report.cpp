#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <string>

#include "../test_support.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/report.hpp"

using namespace retiretier;
using Catch::Matchers::ContainsSubstring;

namespace {

nlohmann::json plan_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2028, "filing_status": "mfj", "state": "us-wi",
    "people": [
      {"name": "Ash", "birth_date": "1952-02-01", "traditional_balance": "300000", "roth_balance": "50000",
       "social_security_annual": "30000", "social_security_start_year": 2018, "death_date": "2027-05-01"},
      {"name": "Kit", "birth_date": "1954-07-01", "traditional_balance": "100000",
       "social_security_annual": "12000", "social_security_start_year": 2020}],
    "magi_history": {"2024": {"magi": "90000", "filing_status": "mfj"},
                     "2025": {"magi": "90000", "filing_status": "mfj"}},
    "investment_return": "0.05", "ss_cola": "0.02",
    "spending": "70000", "cash_balance": "10000", "cash_return": "0.03",
    "ending_traditional_tax_rate": "0.2",
    "brokerage": {"balance": "200000", "basis": "150000", "dividend_yield": "0.02", "price_return": "0.04",
                  "step_up_at_death": "half"},
    "variants": [{"name": "fill 12% </script><b>", "patch": {"conversions": {"strategy": "fill_bracket", "fill_rate": "0.12"}}}]
  })");
}

// The JSON embedded in a report page.
nlohmann::json embedded(const std::string& html) {
  const std::string open = "<script id=\"report-data\" type=\"application/json\">";
  const auto a = html.find(open);
  REQUIRE(a != std::string::npos);
  const auto b = html.find("</script>", a);
  REQUIRE(b != std::string::npos);
  return nlohmann::json::parse(html.substr(a + open.size(), b - a - open.size()));
}

}  // namespace

TEST_CASE("report: data for each plan, year by year", "[report]") {
  const auto plans = plans_from_json(plan_doc());
  REQUIRE(plans.size() == 2);
  std::vector<PlanResult> results;
  for (const auto& np : plans) results.push_back(run_plan(np.plan, test::rules_dir()));
  const auto data = report_data(plans, results);

  CHECK(data["format"] == 1);
  CHECK(data["stress"].is_null());
  REQUIRE(data["plans"].size() == 2);
  for (std::size_t k = 0; k < 2; ++k) {
    const auto& p = data["plans"][k];
    const auto& r = results[k];
    INFO(p["name"].get<std::string>());
    CHECK(p["name"] == plans[k].name);
    CHECK(p["filing"] == "mfj");
    CHECK(p["state"] == "us-wi");
    CHECK(p["people"][0]["death_date"] == "2027-05-01");
    CHECK_FALSE(p["people"][1].contains("death_date"));
    CHECK(p["has_brokerage"] == true);
    CHECK(p["totals"]["tax"] == r.total.cents());
    CHECK(p["totals"]["federal"] == r.total_federal.cents());
    CHECK(p["ending"]["after_tax"] == r.ending_after_tax->cents());
    CHECK(p["ending"]["brokerage"] == r.ending_brokerage.cents());
    REQUIRE(p["years"].size() == r.years.size());
    for (std::size_t i = 0; i < r.years.size(); ++i) {
      const auto& y = r.years[i];
      const auto& j = p["years"][i];
      Money trad, converted;
      for (const auto& py : y.people) {
        trad += py.traditional_end;
        converted += py.conversion;
      }
      CHECK(j["year"] == y.year);
      CHECK(j["total_tax"] == y.total_tax.cents());
      CHECK(j["federal"] == y.federal.total_federal_tax().cents());
      CHECK(j["state"] == y.state->tax.cents());
      CHECK(j["agi"] == y.federal.agi.cents());
      CHECK(j["traditional_end"] == trad.cents());
      CHECK(j["converted"] == converted.cents());
      CHECK(j["cash_end"] == y.cash_end.cents());
      CHECK(j["notes"].size() == y.notes.size());
    }
    // After the death the survivor alone is listed as alive.
    CHECK(p["years"][2]["filing"] == "single");
    CHECK(p["years"][2]["people"][0]["alive"] == false);
  }
  CHECK_THROWS(report_data(plans, {}));
}

TEST_CASE("report: the page embeds the data safely", "[report]") {
  const auto plans = plans_from_json(plan_doc());
  std::vector<PlanResult> results;
  for (const auto& np : plans) results.push_back(run_plan(np.plan, test::rules_dir()));
  const auto data = report_data(plans, results);
  const auto html = report_html(data);

  CHECK(html.rfind("<!DOCTYPE html>", 0) == 0);
  CHECK_THAT(html, !ContainsSubstring("__RETIRETIER_DATA__"));
  // The plan name holds "</script>": it must not end the data element early.
  CHECK_THAT(html, !ContainsSubstring("fill 12% </script>"));
  CHECK_THAT(html, ContainsSubstring("fill 12% \\u003c/script>"));
  CHECK(embedded(html) == data);
  // Nothing is fetched: the policy forbids it, and no element points anywhere.
  CHECK_THAT(html, ContainsSubstring("default-src 'none'"));
  CHECK_THAT(html, !ContainsSubstring("src=\""));
  CHECK_THAT(html, !ContainsSubstring("href=\""));
}

TEST_CASE("report: stress summary", "[report][stress]") {
  StressResult r;
  for (const char* label : {"a", "b", "c", "d"}) r.sequences.push_back({label, {}});
  const auto run = [](std::int64_t end, std::int64_t tax, std::int64_t unfunded, std::optional<int> first = {}) {
    StressRun x;
    x.ending_after_tax_real = Money::dollars(end);
    x.total_tax = Money::dollars(tax);
    x.total_unfunded = Money::dollars(unfunded);
    x.first_unfunded_year = first;
    return x;
  };
  r.plans.push_back({"base", {run(100, 10, 0), run(300, 30, 0), run(200, 20, 0), run(400, 40, 0)}, {}});
  r.plans.push_back({"other", {run(150, 5, 0), run(0, 7, 50, 2030), run(0, 6, 80, 2029), run(500, 8, 0)}, {}});
  const auto s = summarize_stress(r);
  REQUIRE(s.size() == 2);
  CHECK(s[0].name == "base");
  CHECK(s[0].runs == 4);
  CHECK(s[0].funded == 4);
  CHECK_FALSE(s[0].beats_base);
  CHECK(s[0].p10 == Money::dollars(100));  // nearest rank: ceil(0.1 x 4) = 1st
  CHECK(s[0].p25 == Money::dollars(100));
  CHECK(s[0].p50 == Money::dollars(200));
  CHECK(s[0].p75 == Money::dollars(300));
  CHECK(s[0].p90 == Money::dollars(400));
  CHECK(s[0].median_tax == Money::dollars(20));
  CHECK(s[0].worst == 0);
  CHECK(s[1].funded == 2);
  CHECK(s[1].beats_base == 2u);
  CHECK(s[1].worst == 2);  // tied at 0: the more unfunded
  CHECK(s[1].short_runs == std::vector<std::size_t>{1, 2});

  r.plans[1].own_stock_shares = "brokerage 40%";
  r.plans[1].stocks_at_start = Decimal::parse("0.5");
  ReportStress rs{StressSpec{}, 1928, 2025, r};
  rs.spec.method = StressSpec::Method::Bootstrap;
  rs.spec.seed = 7;
  const auto plans = plans_from_json(plan_doc());
  std::vector<PlanResult> results;
  for (const auto& np : plans) results.push_back(run_plan(np.plan, test::rules_dir()));
  const auto data = report_data(plans, results, &rs);
  const auto& st = data["stress"];
  CHECK(st["method"] == "bootstrap");
  CHECK(st["seed"] == 7);
  CHECK(st["runs"] == 4);
  CHECK(st["history_first_year"] == 1928);
  CHECK(st["plans"][1]["worst_run"] == "c");
  CHECK(st["plans"][1]["beats_base"] == 2);
  CHECK(st["plans"][0]["beats_base"].is_null());
  CHECK(st["plans"][1]["short_runs"][0]["run"] == "b");
  CHECK(st["plans"][1]["short_runs"][0]["first_unfunded_year"] == 2030);
  CHECK(st["plans"][1]["p50"] == Money::dollars(0).cents());
  CHECK_FALSE(st["plans"][0].contains("own_stock_shares"));
  CHECK(st["plans"][1]["own_stock_shares"] == "brokerage 40%");
  CHECK(st["plans"][1]["stocks_at_start"] == "0.5");
  CHECK(st["plans"][1]["stocks_at_end"].is_null());
}

TEST_CASE("report: claiming comparison", "[report][claiming]") {
  auto doc = nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2040, "filing_status": "mfj",
    "people": [
      {"name": "Pat", "birth_date": "1962-04-15", "traditional_balance": "500000",
       "social_security_pia": "3000", "social_security_claim_age": "67"},
      {"name": "Lee", "birth_date": "1964-09-20",
       "social_security_pia": "1200", "social_security_claim_age": "66y6m"}],
    "magi_history": {"2024": {"magi": "120000", "filing_status": "mfj"},
                     "2025": {"magi": "120000", "filing_status": "mfj"}},
    "investment_return": "0.05", "ss_cola": "0.025", "spending": "60000"
  })");
  const auto plans = plans_from_json(doc);
  std::vector<PlanResult> results{run_plan(plans[0].plan, test::rules_dir())};
  RulesCache cache(test::rules_dir());
  ReportClaiming c;
  c.spec.ages = {{{62, 0}, {67, 0}}, {{62, 0}, {66, 6}, {70, 0}}};
  c.spec.horizons = {2035, 2040};
  c.result = compare_claiming(plans[0].plan, c.spec, cache);
  const auto data = report_data(plans, results, nullptr, &c);
  const auto& j = data["claiming"];
  CHECK(j["horizons"] == nlohmann::json::array({2035, 2040}));
  CHECK(j["after_tax"] == false);
  CHECK(j["people"][0]["name"] == "Pat");
  CHECK(j["people"][0]["pia"] == Money::dollars(3000).cents());
  CHECK(j["people"][0]["full_retirement_age"] == "67");
  CHECK(j["people"][1]["plan_age"] == "66y6m");
  CHECK(j["people"][1]["ages"] == nlohmann::json::array({"62", "66y6m", "70"}));
  REQUIRE(j["runs"].size() == 6);
  CHECK(j["runs"][4]["ages"] == nlohmann::json::array({"67", "66y6m"}));
  CHECK(j["runs"][4]["value"][1] == c.result.runs[4].value[1].cents());
  CHECK(j["runs"][4]["social_security"][0] == c.result.runs[4].social_security[0].cents());
  CHECK(report_data(plans, results)["claiming"].is_null());

  // In start-year dollars, when the real result is there.
  ClaimingSpec real_spec = c.spec;
  real_spec.inflation = Decimal::parse("0.025");
  c.real_result = compare_claiming(plans[0].plan, real_spec, cache);
  const auto real = report_data(plans, results, nullptr, &c, Decimal::parse("0.025"))["real"]["claiming"];
  REQUIRE(real["runs"].size() == 6);
  CHECK(real["runs"][4]["value"][1] == c.real_result->runs[4].value[1].cents());
  CHECK(real["runs"][4]["value"][1].get<std::int64_t>() < j["runs"][4]["value"][1].get<std::int64_t>());
  CHECK(real["horizons"] == j["horizons"]);
}

TEST_CASE("report: a survivor's claiming ages", "[report][claiming]") {
  const auto plans = plans_from_json(nlohmann::json::parse(R"({
    "start_year": 2026, "end_year": 2040, "filing_status": "single",
    "people": [{"name": "Lee", "birth_date": "1964-03-15", "traditional_balance": "300000",
      "social_security_pia": "2000", "social_security_claim_age": "70", "survivor_benefit_age": "63",
      "late_spouse": {"birth_date": "1958-02-10", "death_date": "2024-08-10", "social_security_pia": "2400"}}],
    "investment_return": "0.04", "ss_cola": "0.025", "spending": "42000"
  })"));
  const std::vector<PlanResult> results{run_plan(plans[0].plan, test::rules_dir())};
  RulesCache cache(test::rules_dir());
  ReportClaiming c;
  c.spec.ages = {{{62, 0}, {70, 0}}};
  c.spec.survivor_ages = {{62, 0}, {63, 0}, {67, 0}};
  c.result = compare_claiming(plans[0].plan, c.spec, cache);
  CHECK(report_data(plans, results, nullptr, &c)["claiming"]["survivor"].is_null());
  c.survivor = compare_survivor_ages(plans[0].plan, c.spec, cache);
  const auto j = report_data(plans, results, nullptr, &c)["claiming"]["survivor"];
  CHECK(j["name"] == "Lee");
  CHECK(j["other"].is_null());
  CHECK(j["people"][0]["plan_age"] == "70");
  CHECK(j["people"][1]["plan_age"] == "63");
  CHECK(j["people"][1]["ages"] == nlohmann::json::array({"62", "63", "67"}));
  REQUIRE(j["runs"].size() == 6);
  CHECK(j["runs"][4]["ages"] == nlohmann::json::array({"70", "63"}));
  CHECK(j["runs"][4]["value"][0] == c.survivor->result.runs[4].value[0].cents());
}

TEST_CASE("report: start-year dollars for the toggle", "[report][real]") {
  const auto plans = plans_from_json(plan_doc());
  std::vector<PlanResult> results;
  for (const auto& np : plans) results.push_back(run_plan(np.plan, test::rules_dir()));
  const Decimal inflation = Decimal::parse("0.03");

  CHECK(report_data(plans, results)["real"].is_null());
  CHECK(report_data(plans, results, nullptr, nullptr, Decimal{})["real"].is_null());

  const auto data = report_data(plans, results, nullptr, nullptr, inflation);
  const auto& real = data["real"];
  CHECK(real["inflation"] == "0.03");
  CHECK(real["start_year"] == 2026);
  CHECK(real["claiming"].is_null());
  REQUIRE(real["plans"].size() == 2);
  const Deflator d(inflation, 2026, 2028);
  for (std::size_t k = 0; k < 2; ++k) {
    const auto& p = real["plans"][k];
    const auto& r = results[k];
    CHECK(p["name"] == data["plans"][k]["name"]);
    CHECK(p["ending"]["after_tax"] == d.end_of_year(*r.ending_after_tax, 2028).cents());
    CHECK(p["years"][2]["total_tax"] == d.flow(r.years[2].total_tax, 2028).cents());
    CHECK(p["years"][0]["total_tax"] == r.years[0].total_tax.cents());  // the first year is unchanged
    CHECK(p["years"][2]["notes"] == data["plans"][k]["years"][2]["notes"]);
  }
  // The page gets it too.
  CHECK(embedded(report_html(data))["real"] == real);
}

TEST_CASE("report: strategy search", "[report][search]") {
  auto doc = plan_doc();
  doc.erase("variants");
  const auto plans = plans_from_json(doc);
  std::vector<PlanResult> results{run_plan(plans[0].plan, test::rules_dir())};
  RulesCache cache(test::rules_dir());
  SearchSpec spec;
  spec.fill_rates = {std::nullopt, Decimal::parse("0.12")};
  spec.irmaa_tiers = {std::nullopt, 0};
  ReportSearch s{search_strategies(plans[0].plan, spec, cache), std::nullopt};
  spec.inflation = Decimal::parse("0.03");
  s.real_result = search_strategies(plans[0].plan, spec, cache);

  CHECK(report_data(plans, results)["search"].is_null());
  const auto data = report_data(plans, results, nullptr, nullptr, Decimal::parse("0.03"), &s);
  const auto& j = data["search"];
  CHECK(j["after_tax"] == true);
  CHECK(j["combinations"] == s.result.combinations);
  REQUIRE(j["runs"].size() == s.result.runs.size());
  CHECK(j["runs"][0]["strategy"] == s.result.runs[0].strategy.label());
  CHECK(j["runs"][0]["value"] == s.result.runs[0].value.cents());
  CHECK(j["runs"][0]["alike"].size() == s.result.runs[0].alike.size());
  CHECK(j["as_written"]["value"] == s.result.as_written.value.cents());
  CHECK(j["as_written_rank"] == s.result.as_written_rank);
  const auto& real = data["real"]["search"];
  CHECK(real["runs"][0]["value"] == s.real_result->runs[0].value.cents());
  CHECK(embedded(report_html(data))["search"] == j);
}

TEST_CASE("report: each year carries its IRMAA MAGI and tier", "[report][irmaa]") {
  const auto plans = plans_from_json(test::read_json(test::source_dir() / "docs/example-plan.json"));
  std::vector<PlanResult> results;
  for (const auto& np : plans) results.push_back(run_plan(np.plan, test::rules_dir()));
  const auto data = report_data(plans, results);
  const auto& years = data["plans"][0]["years"];
  REQUIRE(years.size() == results[0].years.size());
  bool saw_tier = false;
  for (std::size_t i = 0; i < results[0].years.size(); ++i) {
    const auto& y = results[0].years[i];
    CHECK(years[i]["magi"] == y.federal.irmaa_magi.cents());
    std::optional<int> tier;
    for (const auto& q : y.people) {
      if (q.irmaa.computed()) tier = std::max(tier.value_or(0), q.irmaa.year().tier);
    }
    if (tier) {
      CHECK(years[i]["irmaa_tier"] == *tier);
      saw_tier = saw_tier || *tier > 0;
    } else {
      CHECK(years[i]["irmaa_tier"].is_null());
    }
  }
  CHECK(saw_tier);
  // The same serializer serves retiretier-cli plan --json.
  CHECK(plan_result_json(plans[0], results[0]) == data["plans"][0]);

  // No MAGI on record: the tier is null, never 0.
  auto doc = test::read_json(test::source_dir() / "docs/example-plan.json");
  doc.erase("magi_history");
  doc.erase("variants");
  const Plan bare = plan_from_json(doc);
  const PlanResult br = run_plan(bare, test::rules_dir());
  REQUIRE(br.years[0].irmaa_unknown);
  CHECK(plan_result_json(NamedPlan{"plan", bare}, br)["years"][0]["irmaa_tier"].is_null());
}

TEST_CASE("report: parametric Monte Carlo fan chart JSON and self-contained HTML", "[report][monte-carlo]") {
  const auto plans = plans_from_json(plan_doc());
  std::vector<PlanResult> results;
  for (const auto& np : plans) results.push_back(run_plan(np.plan, test::rules_dir()));

  StressSpec spec;
  spec.method = StressSpec::Method::Parametric;
  spec.inflation = Decimal::parse("0.025");
  spec.mean_return = Decimal::parse("0.07");
  spec.stddev_return = Decimal::parse("0.12");
  spec.runs = 40;
  spec.seed = 19;
  spec.threads = 2;

  ReportStress rs;
  rs.spec = spec;
  rs.result = run_parametric_monte_carlo(plans, spec, test::rules_dir());

  const auto data = report_data(plans, results, &rs, nullptr, spec.inflation);
  const auto& st = data["stress"];
  CHECK(st["method"] == "parametric");
  CHECK(st["runs"] == 40);
  CHECK(st["seed"] == 19);
  CHECK(st["mean_return"] == "0.07");
  CHECK(st["stddev_return"] == "0.12");
  REQUIRE(st["plans"].size() == plans.size());
  const auto& bands = st["plans"][0]["bands"];
  REQUIRE(bands.size() == 3);
  for (const auto& b : bands) {
    CHECK(b["p10"].get<std::int64_t>() <= b["p25"].get<std::int64_t>());
    CHECK(b["p25"].get<std::int64_t>() <= b["p50"].get<std::int64_t>());
    CHECK(b["p50"].get<std::int64_t>() <= b["p75"].get<std::int64_t>());
    CHECK(b["p75"].get<std::int64_t>() <= b["p90"].get<std::int64_t>());
    CHECK(b["p10_real"].get<std::int64_t>() <= b["p50_real"].get<std::int64_t>());
    CHECK(b["p50_real"].get<std::int64_t>() <= b["p90_real"].get<std::int64_t>());
  }

  const std::string html = report_html(data);
  CHECK(html.find("default-src 'none'") != std::string::npos);
  CHECK(html.find("function fanChart(") != std::string::npos);
  CHECK(html.find("\"method\":\"parametric\"") != std::string::npos);
  CHECK(html.find("https://") == std::string::npos);
  CHECK(html.find("<script src=") == std::string::npos);
  CHECK(html.find("<link ") == std::string::npos);
}
