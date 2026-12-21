#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <filesystem>
#include <string>

#include <nlohmann/json.hpp>

#include "retiretier/citations.hpp"
#include "retiretier/early_withdrawal.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/report.hpp"

namespace {

using nlohmann::json;
using namespace retiretier;

std::filesystem::path rules_dir() { return std::filesystem::path(RETIRETIER_SOURCE_DIR) / "rules"; }

PlanResult run_doc(const json& doc) { return run_plan(plan_from_json(doc), rules_dir()); }

bool has_note(const PlanYear& y, const std::string& needle) {
  return std::any_of(y.notes.begin(), y.notes.end(),
                     [&](const std::string& n) { return n.find(needle) != std::string::npos; });
}

json base_young_plan() {
  return json{{"name", "early-retiree"},
              {"start_year", 2026},
              {"end_year", 2028},
              {"filing_status", "single"},
              {"people",
               json::array({{{"name", "Alex"},
                             {"birth_date", "1972-06-15"},
                             {"traditional_balance", "400000"},
                             {"roth_balance", "100000"}}})},
              {"investment_return", "0.00"},
              {"ss_cola", "0.02"},
              {"rules_growth", {{"cpi_u", "0.025"}, {"chained_cpi_u", "0.023"}, {"part_b_premium", "0.05"},
                                {"awi", "0.035"}, {"part_d_premium", "0.06"}}}};
}

}  // namespace

TEST_CASE("early_withdrawal: age 59 1/2 start-of-year boundary", "[early_withdrawal]") {
  const Decimal age_59_5 = Decimal::parse("59.5");
  CHECK_FALSE(is_under_penalty_free_age(Date::parse("1966-07-01"), age_59_5, 2026));
  CHECK(is_under_penalty_free_age(Date::parse("1966-07-02"), age_59_5, 2026));
  CHECK_FALSE(is_under_penalty_free_age(Date::parse("1966-07-02"), age_59_5, 2027));
}

TEST_CASE("early_withdrawal: 10% penalty on under-59 1/2 traditional withdrawal vs $0 at 59 1/2+", "[early_withdrawal]") {
  json doc = base_young_plan();
  doc["people"][0]["planned_withdrawals"] = {{"2026", "50000"}};
  const PlanResult r = run_doc(doc);
  const PlanYear& y = r.years[0];
  CHECK(y.people[0].withdrawal == Money::dollars(50000));
  CHECK(y.people[0].early_withdrawal_penalty == Money::dollars(5000));
  CHECK(y.early_withdrawal_penalty == Money::dollars(5000));
  CHECK(r.total_early_withdrawal_penalty == Money::dollars(5000));
  CHECK(y.total_tax == y.federal.total_federal_tax() + y.irmaa_surcharge + y.payroll_tax + y.early_withdrawal_penalty);
  CHECK(has_note(y, "early-withdrawal penalty 5000.00"));

  doc["people"][0]["birth_date"] = "1966-03-10";
  const PlanResult r_older = run_doc(doc);
  CHECK(r_older.years[0].early_withdrawal_penalty == Money{});
  CHECK(r_older.total_early_withdrawal_penalty == Money{});
}

TEST_CASE("early_withdrawal: spending solver grosses up for 10% penalty", "[early_withdrawal]") {
  json doc = base_young_plan();
  doc["end_year"] = 2026;
  doc["spending"] = "40000";
  doc["cash_balance"] = "0";
  doc["cash_return"] = "0.00";
  const PlanResult r = run_doc(doc);
  const PlanYear& y = r.years[0];
  CHECK(y.unfunded == Money{});
  CHECK(y.early_withdrawal_penalty > Money{});
  CHECK(y.early_withdrawal_penalty == multiply(y.people[0].withdrawal, Decimal::parse("0.10")));
  CHECK(y.people[0].withdrawal - y.total_tax - y.spending >= Money{});
  CHECK(y.people[0].withdrawal - y.total_tax - y.spending < Money::dollars(2));
}

TEST_CASE("early_withdrawal: Rule of 55 waives penalty on employer-plan balance when separated at 55+",
          "[early_withdrawal]") {
  json doc = base_young_plan();
  doc["people"][0]["birth_date"] = "1971-04-01";
  doc["people"][0]["retirement_date"] = "2026-01-01";
  doc["people"][0]["rule_of_55_balance"] = "150000";
  doc["people"][0]["planned_withdrawals"] = {{"2026", "50000"}};
  const PlanResult r = run_doc(doc);
  CHECK(r.years[0].people[0].rule_of_55_exempt == Money::dollars(50000));
  CHECK(r.years[0].early_withdrawal_penalty == Money{});
  CHECK(has_note(r.years[0], "Rule of 55 exempts 50000.00"));

  doc["people"][0]["planned_withdrawals"] = {{"2026", "180000"}};
  const PlanResult r_partial = run_doc(doc);
  CHECK(r_partial.years[0].people[0].rule_of_55_exempt == Money::dollars(150000));
  CHECK(r_partial.years[0].early_withdrawal_penalty == Money::dollars(3000));

  json doc_54 = base_young_plan();
  doc_54["people"][0]["birth_date"] = "1972-04-01";
  doc_54["people"][0]["separation_year"] = 2026;
  doc_54["people"][0]["rule_of_55_balance"] = "150000";
  doc_54["people"][0]["planned_withdrawals"] = {{"2026", "50000"}};
  const PlanResult r_54 = run_doc(doc_54);
  CHECK(r_54.years[0].people[0].rule_of_55_exempt == Money{});
  CHECK(r_54.years[0].early_withdrawal_penalty == Money::dollars(5000));
}

TEST_CASE("early_withdrawal: 72(t) SEPP fixed, RMD, fixed amortization, excess penalty, and 5-year / 59.5 duration",
          "[early_withdrawal]") {
  json doc = base_young_plan();
  doc["end_year"] = 2033;
  doc["people"][0]["birth_date"] = "1969-03-01";
  doc["people"][0]["sepp"] = {{"start_year", 2026}, {"method", "fixed"}, {"annual_amount", "20000"}};
  const PlanResult r = run_doc(doc);
  for (int i = 0; i < 5; ++i) {
    CHECK(r.years[static_cast<std::size_t>(i)].people[0].sepp_withdrawal == Money::dollars(20000));
    CHECK(r.years[static_cast<std::size_t>(i)].early_withdrawal_penalty == Money{});
  }
  CHECK(r.years[5].people[0].sepp_withdrawal == Money{});
  CHECK(r.years[0].people[0].sepp_exempt == Money::dollars(20000));

  json doc_excess = doc;
  doc_excess["end_year"] = 2026;
  doc_excess["people"][0]["planned_withdrawals"] = {{"2026", "35000"}};
  const PlanResult r_ex = run_doc(doc_excess);
  CHECK(r_ex.years[0].people[0].sepp_exempt == Money::dollars(20000));
  CHECK(r_ex.years[0].early_withdrawal_penalty == Money::dollars(1500));
  CHECK(has_note(r_ex.years[0], "exceeded 72(t) SEPP schedule"));

  json doc_rmd = base_young_plan();
  doc_rmd["end_year"] = 2027;
  doc_rmd["people"][0]["sepp"] = {{"start_year", 2026}, {"method", "rmd"}, {"initial_balance", "325000"}};
  const PlanResult r_rmd = run_doc(doc_rmd);
  CHECK(r_rmd.years[0].people[0].sepp_withdrawal == Money::dollars(10000));
  CHECK(r_rmd.years[0].early_withdrawal_penalty == Money{});

  json doc_amort = base_young_plan();
  doc_amort["end_year"] = 2028;
  doc_amort["people"][0]["sepp"] = {{"start_year", 2026}, {"method", "fixed_amortization"},
                                    {"initial_balance", "400000"}, {"interest_rate", "0.05"}};
  const PlanResult r_amort = run_doc(doc_amort);
  const Money expected = sepp_fixed_amortization_amount(Money::dollars(400000), 54, Decimal::parse("0.05"));
  CHECK(expected > Money::dollars(24000));
  CHECK(expected < Money::dollars(26000));
  CHECK(r_amort.years[0].people[0].sepp_withdrawal == expected);
  CHECK(r_amort.years[1].people[0].sepp_withdrawal == expected);
  CHECK(r_amort.years[2].people[0].sepp_withdrawal == expected);
  CHECK(r_amort.total_early_withdrawal_penalty == Money{});
}

TEST_CASE("early_withdrawal: Roth contribution basis tax/penalty-free; earnings before 59 1/2 taxed + 10% penalty",
          "[early_withdrawal]") {
  json doc = base_young_plan();
  doc["end_year"] = 2026;
  doc["people"][0]["traditional_balance"] = "0";
  doc["people"][0]["roth_balance"] = "100000";
  doc["people"][0]["roth_contribution_basis"] = "60000";
  doc["spending"] = "30000";
  doc["cash_balance"] = "0";
  doc["cash_return"] = "0.00";
  const PlanResult r_basis = run_doc(doc);
  const PlanYear& yb = r_basis.years[0];
  CHECK(yb.people[0].roth_withdrawal == Money::dollars(30000));
  CHECK(yb.people[0].roth_basis_withdrawn == Money::dollars(30000));
  CHECK(yb.people[0].roth_earnings_withdrawn == Money{});
  CHECK(yb.people[0].roth_basis_end == Money::dollars(30000));
  CHECK(yb.federal.total_federal_tax() == Money{});
  CHECK(yb.early_withdrawal_penalty == Money{});
  CHECK(has_note(yb, "covered by contribution basis"));

  doc["people"][0]["roth_contribution_basis"] = "40000";
  doc["spending"] = "70000";
  const PlanResult r_earn = run_doc(doc);
  const PlanYear& ye = r_earn.years[0];
  CHECK(ye.unfunded == Money{});
  CHECK(ye.people[0].roth_basis_withdrawn == Money::dollars(40000));
  CHECK(ye.people[0].roth_earnings_withdrawn > Money::dollars(30000));
  CHECK(ye.people[0].roth_basis_end == Money{});
  CHECK(ye.federal.total_federal_tax() > Money{});
  CHECK(ye.early_withdrawal_penalty == multiply(ye.people[0].roth_earnings_withdrawn, Decimal::parse("0.10")));
  CHECK(has_note(ye, "Roth withdrawal before 59 1/2"));
}

TEST_CASE("early_withdrawal: validation, real dollars, report HTML/JSON, and citations", "[early_withdrawal]") {
  {
    json bad = base_young_plan();
    bad["people"][0]["rule_of_55_balance"] = "500000";
    CHECK_THROWS_AS(run_doc(bad), std::invalid_argument);
  }
  {
    json bad = base_young_plan();
    bad["people"][0]["roth_contribution_basis"] = "150000";
    CHECK_THROWS_AS(run_doc(bad), std::invalid_argument);
  }
  {
    json bad = base_young_plan();
    bad["people"][0]["sepp"] = {{"start_year", 2026}, {"method", "fixed"}};
    CHECK_THROWS_AS(run_doc(bad), std::invalid_argument);
  }

  json doc = base_young_plan();
  doc["people"][0]["planned_withdrawals"] = {{"2026", "20000"}, {"2027", "20000"}};
  const Plan plan = plan_from_json(doc);
  const PlanResult r = run_plan(plan, rules_dir());
  CHECK(r.total_early_withdrawal_penalty == Money::dollars(4000));

  const PlanResult real = to_start_year_dollars(plan, r, Decimal::parse("0.03"));
  CHECK(real.years[0].early_withdrawal_penalty == Money::dollars(2000));
  CHECK(real.years[1].early_withdrawal_penalty < Money::dollars(2000));
  CHECK(real.total_early_withdrawal_penalty ==
        real.years[0].early_withdrawal_penalty + real.years[1].early_withdrawal_penalty);

  const json rj = report_data({{"early-retiree", plan}}, {r});
  CHECK(rj["plans"][0]["totals"]["early_withdrawal_penalty"] == 400000);
  CHECK(rj["plans"][0]["years"][0]["early_withdrawal_penalty"] == 200000);
  const std::string html = report_html(rj);
  CHECK(html.find("default-src 'none'") != std::string::npos);
  CHECK(html.find("Early penalty") != std::string::npos);

  const CitationCatalog cat = load_citation_catalog(rules_dir());
  const auto ex_pen = explain_year_metric(plan, r, 0, MetricKey::EarlyWithdrawalPenalty, cat);
  CHECK(ex_pen.formatted_value == "$2,000");
  bool has_72t = false;
  for (const auto& c : ex_pen.citations) {
    if (c.ref_id == "usc-26-72t") has_72t = true;
  }
  CHECK(has_72t);
  const auto ex_tot = explain_year_metric(plan, r, 0, MetricKey::TotalTax, cat);
  bool tot_has_72t = false;
  for (const auto& c : ex_tot.citations) {
    if (c.ref_id == "usc-26-72t") tot_has_72t = true;
  }
  CHECK(tot_has_72t);
}
