#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <cstdlib>
#include <string>

#include "../test_support.hpp"
#include "retiretier/citations.hpp"
#include "retiretier/heir_estate.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/report.hpp"
#include "retiretier/rules.hpp"

using namespace retiretier;

namespace {

const std::filesystem::path kRules = std::filesystem::path(RETIRETIER_SOURCE_DIR) / "rules";

// A synthetic one-person plan. All figures are made up.
nlohmann::json base_doc() {
  return nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2040,
    "filing_status": "single",
    "people": [
      {"name": "Alex", "birth_date": "1960-05-10", "traditional_balance": "800000", "roth_balance": "100000",
       "social_security_annual": "24000", "social_security_start_year": 2027}
    ],
    "investment_return": "0.05",
    "ss_cola": "0.02",
    "rules_growth": {"cpi_u": "0.025", "chained_cpi_u": "0.023", "part_b_premium": "0.05", "awi": "0.035",
                     "part_d_premium": "0.06"},
    "spending": "45000",
    "spending_growth": "0.025",
    "cash_balance": "50000",
    "cash_return": "0.02",
    "inflation": "0.03"
  })");
}

PlanResult endings(Money traditional, Money roth, Money brokerage, Money basis, Money cash, Money mortgage = {}) {
  PlanResult r;
  r.ending_traditional = traditional;
  r.ending_roth = roth;
  r.ending_brokerage = brokerage;
  r.ending_brokerage_basis = basis;
  r.ending_cash = cash;
  r.ending_mortgage_balance = mortgage;
  return r;
}

}  // namespace

TEST_CASE("heir estate: exact integer-cent heir tax at 0%, 24%, 32% and 37%", "[heir]") {
  Plan plan = plan_from_json(base_doc());
  const PlanResult r = endings(Money::from_cents(100000001), Money::dollars(200000), Money::dollars(300000),
                               Money::dollars(100000), Money::dollars(50000));
  struct Case {
    const char* rate;
    std::int64_t tax;
  };
  // 1,000,000.01 x rate, rounded half away from zero to the cent.
  for (const Case c : {Case{"0", 0}, Case{"0.24", 24000000}, Case{"0.32", 32000000}, Case{"0.37", 37000000}}) {
    plan.heir_marginal_rate = Decimal::parse(c.rate);
    const HeirEstateSummary h = heir_estate(plan, r);
    CHECK(h.traditional_heir_tax.cents() == c.tax);
    CHECK(h.traditional_after_tax == h.traditional - h.traditional_heir_tax);
    CHECK(h.gross_ending == Money::from_cents(100000001) + Money::dollars(550000));
    CHECK(h.net_after_tax_estate.cents() == h.gross_ending.cents() - c.tax);
    CHECK_FALSE(h.heir_rate_is_default);
  }
  // Half-cent rounding: 0.10 x 0.25 = 0.025 -> 0.03.
  plan.heir_marginal_rate = Decimal::parse("0.25");
  CHECK(heir_estate(plan, endings(Money::from_cents(10), {}, {}, {}, {})).traditional_heir_tax.cents() == 3);
  // 333.33 x 0.37 = 123.3321 -> 123.33
  plan.heir_marginal_rate = Decimal::parse("0.37");
  CHECK(heir_estate(plan, endings(Money::from_cents(33333), {}, {}, {}, {})).traditional_heir_tax.cents() == 12333);
}

TEST_CASE("heir estate: default 24% when heir_marginal_rate is unset; JSON backward compatible", "[heir]") {
  const Plan plan = plan_from_json(base_doc());
  CHECK_FALSE(plan.heir_marginal_rate.has_value());
  CHECK(heir_marginal_rate(plan) == Decimal::parse("0.24"));
  const HeirEstateSummary h = heir_estate(plan, run_plan(plan, kRules));
  CHECK(h.heir_rate_is_default);
  CHECK(h.heir_marginal_rate == Decimal::parse("0.24"));

  auto doc = base_doc();
  doc["heir_marginal_rate"] = "0.32";
  CHECK(plan_from_json(doc).heir_marginal_rate == std::optional<Decimal>(Decimal::parse("0.32")));
  doc["heir_marginal_rate"] = "1.5";
  CHECK_THROWS(plan_from_json(doc));
  doc["heir_marginal_rate"] = "-0.1";
  CHECK_THROWS(plan_from_json(doc));

  // Existing results are unchanged by the new field.
  const PlanResult a = run_plan(plan, kRules);
  doc["heir_marginal_rate"] = "0.37";
  const PlanResult b = run_plan(plan_from_json(doc), kRules);
  CHECK(a.ending_traditional == b.ending_traditional);
  CHECK(a.ending_roth == b.ending_roth);
  CHECK(a.total == b.total);
}

TEST_CASE("heir estate: step-up in basis on taxable brokerage", "[heir]") {
  Plan plan = plan_from_json(base_doc());
  plan.heir_marginal_rate = Decimal::parse("0.37");
  const HeirEstateSummary h =
      heir_estate(plan, endings(Money{}, Money{}, Money::dollars(900000), Money::dollars(100000), Money{}));
  CHECK(h.brokerage_gain_stepped_up == Money::dollars(800000));
  CHECK(h.net_after_tax_estate == Money::dollars(900000));
  CHECK(h.traditional_heir_tax == Money{});
  // Basis above value: no negative "gain".
  const HeirEstateSummary g =
      heir_estate(plan, endings(Money{}, Money{}, Money::dollars(90000), Money::dollars(100000), Money{}));
  CHECK(g.brokerage_gain_stepped_up == Money{});
}

TEST_CASE("heir estate: a mortgage still owed is reported, not subtracted", "[heir]") {
  const Plan plan = plan_from_json(base_doc());
  const HeirEstateSummary h = heir_estate(
      plan, endings(Money::dollars(100000), Money{}, Money{}, Money{}, Money{}, Money::dollars(150000)));
  CHECK(h.mortgage == Money::dollars(150000));
  CHECK(h.net_after_tax_estate == Money::dollars(76000));
}

TEST_CASE("heir estate: Roth wins for heirs while gross ending balances favor traditional", "[heir]") {
  // Traditional-heavy: no conversions. Roth-heavy: convert, filling the 24% bracket.
  auto trad_doc = base_doc();
  trad_doc["heir_marginal_rate"] = "0.32";
  auto roth_doc = trad_doc;
  roth_doc["conversions"] = {{"strategy", "fill_bracket"}, {"fill_rate", "0.24"}};
  const Plan trad = plan_from_json(trad_doc);
  const Plan roth = plan_from_json(roth_doc);
  const HeirEstateSummary ht = heir_estate(trad, run_plan(trad, kRules));
  const HeirEstateSummary hr = heir_estate(roth, run_plan(roth, kRules));
  INFO("gross traditional " << ht.gross_ending.to_string() << " roth " << hr.gross_ending.to_string());
  INFO("heirs traditional " << ht.net_after_tax_estate.to_string() << " roth " << hr.net_after_tax_estate.to_string());
  CHECK(hr.roth > ht.roth);
  CHECK(hr.traditional < ht.traditional);
  CHECK(ht.gross_ending > hr.gross_ending);
  CHECK(hr.net_after_tax_estate > ht.net_after_tax_estate);
}

TEST_CASE("heir estate: real-dollars consistency", "[heir][real]") {
  auto doc = base_doc();
  doc["heir_marginal_rate"] = "0.32";
  const Plan plan = plan_from_json(doc);
  const PlanResult nominal = run_plan(plan, kRules);
  const PlanResult real = to_start_year_dollars(plan, nominal, Decimal::parse("0.03"));
  const HeirEstateSummary hn = heir_estate(plan, nominal);
  const HeirEstateSummary hr = heir_estate(plan, real);
  const Deflator d(Decimal::parse("0.03"), plan.start_year, plan.end_year);
  CHECK(hr.traditional == d.end_of_year(hn.traditional, plan.end_year));
  CHECK(hr.gross_ending < hn.gross_ending);
  CHECK(hr.gross_ending == hr.traditional + hr.roth + hr.brokerage + hr.cash);
  CHECK(hr.traditional_heir_tax == multiply(hr.traditional, Decimal::parse("0.32")));
  CHECK(hr.net_after_tax_estate == hr.gross_ending - hr.traditional_heir_tax);
  // Deflating is linear up to rounding: within a few cents of the deflated nominal figure.
  const Money deflated = d.end_of_year(hn.net_after_tax_estate, plan.end_year);
  CHECK(std::llabs(deflated.cents() - hr.net_after_tax_estate.cents()) <= 3);
}

TEST_CASE("heir estate: report JSON and self-contained HTML report", "[heir][report]") {
  const Plan plan = plan_from_json(base_doc());
  const PlanResult r = run_plan(plan, kRules);
  const auto data = report_data({{"synthetic", plan}}, {r}, nullptr, nullptr, Decimal::parse("0.03"));
  const auto& j = data["plans"][0]["heir_estate"];
  const HeirEstateSummary h = heir_estate(plan, r);
  CHECK(j["net_after_tax_estate"].get<std::int64_t>() == h.net_after_tax_estate.cents());
  CHECK(j["traditional_heir_tax"].get<std::int64_t>() == h.traditional_heir_tax.cents());
  CHECK(j["ird_deduction"].get<std::int64_t>() == h.ird_deduction.cents());
  CHECK(j["heir_marginal_rate"] == "0.24");
  CHECK(j["heir_rate_is_default"] == true);
  REQUIRE(data["real"]["plans"][0].contains("heir_estate"));
  const std::string html = report_html(data);
  CHECK(html.find("After-tax estate to heirs (SECURE 2.0)") != std::string::npos);
  CHECK(html.find("After-tax estate to heirs\", get") != std::string::npos);
  CHECK(html.find("default-src 'none'") != std::string::npos);
  CHECK(html.find("src=\"http") == std::string::npos);
  CHECK(html.find("href=\"http") == std::string::npos);
}

TEST_CASE("heir estate: cited rules and explanation", "[heir][citations][rules]") {
  for (const int year : {2025, 2026, 2027}) {
    const RuleSet rules = RuleSet::load_file(kRules / "us-federal" / (std::to_string(year) + ".json"));
    CHECK(rules.find("fed.inherited_ira.ten_year_period") != nullptr);
    CHECK(rules.find("fed.inherited_roth.beneficiary_tax_rate") != nullptr);
    CHECK(rules.find("fed.inherited_property.step_up_tax_rate") != nullptr);
  }
  const Plan plan = plan_from_json(base_doc());
  const PlanResult r = run_plan(plan, kRules);
  const CitationCatalog catalog = load_citation_catalog(kRules);
  const auto ex = explain_summary_metric(plan, r, MetricKey::SummaryHeirEstate, catalog);
  CHECK(ex.title == "After-Tax Estate to Heirs (Summary)");
  CHECK(!ex.citations.empty());
  bool ten_year = false;
  for (const auto& c : ex.citations) ten_year = ten_year || c.ref_id == "usc-26-401";
  CHECK(ten_year);
  CHECK(ex.steps.size() >= 8);
}

TEST_CASE("heir estate: the accounts' share of estate tax and charity comes out", "[heir][estate]") {
  Plan plan = plan_from_json(base_doc());
  plan.heir_marginal_rate = Decimal::parse("0");
  PlanResult r = endings(Money::dollars(3'000'000), Money::dollars(1'000'000), Money{}, Money{}, Money{});
  // The estate also holds 1,000,000 of other assets: the accounts are 4/5.
  r.ending_estate = Money::dollars(5'000'000);
  r.ending_estate_tax = Money::dollars(400'000);
  r.ending_estate_charity = Money::parse("100000.01");
  const HeirEstateSummary h = heir_estate(plan, r);
  CHECK(h.estate_tax == Money::dollars(320'000));
  CHECK(h.charity == Money::parse("80000.01"));  // 80,000.008 rounds to the cent
  CHECK(h.net_after_tax_estate == Money::dollars(4'000'000) - h.estate_tax - h.charity);

  // No other assets: all of it.
  r.ending_estate = Money::dollars(4'000'000);
  CHECK(heir_estate(plan, r).estate_tax == Money::dollars(400'000));
  // No estate figured (no rules): nothing.
  r.ending_estate = Money{};
  CHECK(heir_estate(plan, r).estate_tax == Money{});
}

TEST_CASE("heir estate: the IRC 691(c) deduction comes off the traditional balance", "[heir][estate]") {
  Plan plan = plan_from_json(base_doc());
  plan.heir_marginal_rate = Decimal::parse("0.32");
  PlanResult r = endings(Money::dollars(2'000'000), Money{}, Money{}, Money{}, Money{});
  r.ending_estate = Money::dollars(20'000'000);
  r.ending_estate_tax = Money::dollars(2'000'000);
  r.ending_estate_tax_on_ird = Money::dollars(800'000);
  HeirEstateSummary h = heir_estate(plan, r);
  CHECK(h.ird_deduction == Money::dollars(800'000));
  CHECK(h.traditional_heir_tax == Money::dollars(384'000));  // (2,000,000 - 800,000) x 32%
  CHECK(h.traditional_after_tax == Money::dollars(1'616'000));
  // Never more than the balance.
  r.ending_estate_tax_on_ird = Money::dollars(3'000'000);
  h = heir_estate(plan, r);
  CHECK(h.ird_deduction == Money::dollars(2'000'000));
  CHECK(h.traditional_heir_tax == Money{});
}
