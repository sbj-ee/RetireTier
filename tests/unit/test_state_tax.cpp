#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "../test_support.hpp"
#include "retiretier/citations.hpp"
#include "retiretier/household_taxes.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/report.hpp"
#include "retiretier/rules.hpp"
#include "retiretier/state_tax.hpp"

using retiretier::CitationCatalog;
using retiretier::Date;
using retiretier::Filing;
using retiretier::FilingStatus;
using retiretier::HouseholdIncome;
using retiretier::HouseholdTax;
using retiretier::HouseholdTaxes;
using retiretier::HouseholdYear;
using retiretier::MetricKey;
using retiretier::Money;
using retiretier::NamedPlan;
using retiretier::Filer;
using retiretier::Plan;
using retiretier::PlanResult;
using retiretier::RuleSet;
using retiretier::Rules;
using retiretier::Trace;
using retiretier::WisconsinTax;

namespace {

bool trace_has_rule(const Trace& trace, const std::string& rule_id) {
  return std::any_of(trace.uses().begin(), trace.uses().end(),
                     [&](const auto& u) { return u.rule_id == rule_id && !u.refs.empty(); });
}

HouseholdYear sample_mfj_retiree(int tax_year, int primary_birth_year, int spouse_birth_year) {
  HouseholdYear h;
  h.tax_year = tax_year;
  h.filing = Filing{FilingStatus::MarriedJoint, false};
  h.primary = Filer{Date{primary_birth_year, 4, 15}};
  h.spouse = Filer{Date{spouse_birth_year, 8, 20}};
  return h;
}

nlohmann::json synthetic_plan_json(const std::string& state_code) {
  nlohmann::json j = nlohmann::json::parse(R"({
    "start_year": 2026,
    "end_year": 2030,
    "filing_status": "mfj",
    "investment_return": "0.05",
    "spending": "90000",
    "spending_growth": "0.02",
    "cash_balance": "40000",
    "cash_return": "0.03",
    "ending_traditional_tax_rate": "0.22",
    "people": [
      {
        "name": "Alex",
        "birth_date": "1960-05-10",
        "traditional_balance": "600000",
        "roth_balance": "150000",
        "social_security_annual": "33600", "social_security_start_year": 2026
      },
      {
        "name": "Jordan",
        "birth_date": "1961-09-12",
        "traditional_balance": "400000",
        "roth_balance": "100000",
        "social_security_annual": "26400", "social_security_start_year": 2026
      }
    ],
    "conversions": { "strategy": "fill_bracket", "fill_rate": "0.22" }
  })");
  if (!state_code.empty()) j["state"] = state_code;
  return j;
}

}  // namespace

TEST_CASE("all TN, FL, TX, AZ rule packs for 2025-2027 load and pass validation", "[state_tax][rules]") {
  const auto rules_dir = retiretier::test::rules_dir();
  for (const std::string jur : {"us-tn", "us-fl", "us-tx", "us-az"}) {
    for (int year : {2025, 2026, 2027}) {
      INFO("jurisdiction=" << jur << " year=" << year);
      const auto rs = RuleSet::load_for_year(rules_dir, jur, year);
      CHECK(rs.jurisdiction() == jur);
      CHECK(rs.tax_year() == year);
      CHECK(rs.status() == "published");
      CHECK(!rs.stale());
      CHECK(!rs.rules().empty());
      CHECK(!rs.references().empty());
    }
  }
}

TEST_CASE("supported_states includes WI, TN, FL, TX, AZ and excludes restricted states", "[state_tax]") {
  for (const char* ok : {"us-wi", "us-tn", "us-fl", "us-tx", "us-az"}) {
    CHECK(retiretier::is_supported_state(ok));
    CHECK(!retiretier::state_display_name(ok).empty());
    CHECK(!retiretier::state_primary_rule_prefix(ok).empty());
  }
  for (const char* excluded : {"us-ca", "us-il", "us-wa", "us-dc", "us-ct", "us-me", "us-ma", "us-nh", "us-ri",
                               "us-vt"}) {
    CHECK(!retiretier::is_supported_state(excluded));
  }
}

TEST_CASE("TN, FL, and TX impose $0 state income tax across all income types with citations traced", "[state_tax]") {
  const auto rules_dir = retiretier::test::rules_dir();
  const auto fed_rs = RuleSet::load_for_year(rules_dir, "us-federal", 2026);

  HouseholdYear h = sample_mfj_retiree(2026, 1958, 1959);
  h.income.wages = Money::dollars(40000);
  h.income.ira_distributions = Money::dollars(50000);
  h.income.roth_conversions = Money::dollars(30000);
  h.income.long_term_capital_gains = Money::dollars(25000);
  h.income.social_security_benefits = Money::dollars(48000);
  h.income.taxable_interest = Money::dollars(6000);
  h.income.ordinary_dividends = Money::dollars(8000);

  for (const auto& [jur, rule_id] : std::vector<std::pair<std::string, std::string>>{
           {"us-tn", "tn.income_tax.rate"},
           {"us-fl", "fl.income_tax.rate"},
           {"us-tx", "tx.income_tax.rate"},
       }) {
    INFO("jurisdiction=" << jur);
    const auto st_rs = RuleSet::load_for_year(rules_dir, jur, 2026);
    Trace trace;
    const Rules st_view{st_rs, trace};
    const HouseholdTaxes res = retiretier::household_taxes(Rules{fed_rs, trace}, &st_view, h);

    REQUIRE(res.state.has_value());
    CHECK(res.state->jurisdiction == jur);
    CHECK(res.state->tax == Money{});
    CHECK(res.state->net_tax == Money{});
    CHECK(res.state->taxable_income == Money{});
    CHECK(res.household.expenses.state_income_tax == Money{});
    CHECK(trace_has_rule(trace, rule_id));
  }
}

TEST_CASE("Arizona flat 2.5% tax: MFJ, Social Security exempt, standard deduction, age 65+ exemption", "[state_tax]") {
  const auto rules_dir = retiretier::test::rules_dir();
  const auto fed_rs = RuleSet::load_for_year(rules_dir, "us-federal", 2026);
  const auto az_rs = RuleSet::load_for_year(rules_dir, "us-az", 2026);

  // Couple both age 65+ in 2026:
  // Ordinary IRA distribution $60,000 + Roth conversion $20,000 + LTCG $20,000 + SS gross $40,000.
  HouseholdYear h = sample_mfj_retiree(2026, 1960, 1961);
  h.income.ira_distributions = Money::dollars(60000);
  h.income.roth_conversions = Money::dollars(20000);
  h.income.long_term_capital_gains = Money::dollars(20000);
  h.income.social_security_benefits = Money::dollars(40000);

  Trace trace;
  const Rules az_view{az_rs, trace};
  const HouseholdTaxes res = retiretier::household_taxes(Rules{fed_rs, trace}, &az_view, h);

  REQUIRE(res.state.has_value());
  const WisconsinTax& az = *res.state;
  CHECK(az.jurisdiction == "us-az");
  // Social Security is 100% subtracted from federal AGI.
  CHECK(az.subtraction_social_security == res.federal.taxable_social_security);
  CHECK(az.subtraction_social_security > Money{});
  // Arizona income = $60k + $20k + $20k = $100,000 (SS fully removed).
  CHECK(az.wisconsin_income == Money::dollars(100000));
  // 2026 MFJ standard deduction = $32,200; both age 65+ => 2 * $2,100 = $4,200.
  CHECK(az.standard_deduction == Money::dollars(32200));
  CHECK(az.exemptions == Money::dollars(4200));
  // Taxable income = $100,000 - $32,200 - $4,200 = $63,600.
  CHECK(az.taxable_income == Money::dollars(63600));
  // Flat 2.5% of $63,600 = $1,590.00.
  CHECK(az.tax == Money::dollars(1590));
  CHECK(az.net_tax == Money::dollars(1590));

  CHECK(trace_has_rule(trace, "az.income_tax.rate"));
  CHECK(trace_has_rule(trace, "az.standard_deduction.mfj"));
  CHECK(trace_has_rule(trace, "az.social_security.exempt_fraction"));
  CHECK(trace_has_rule(trace, "az.exemption.age_65"));
}

TEST_CASE("Arizona single filer under 65 with Treasury and municipal interest", "[state_tax]") {
  const auto rules_dir = retiretier::test::rules_dir();
  const auto fed_rs = RuleSet::load_for_year(rules_dir, "us-federal", 2026);
  const auto az_rs = RuleSet::load_for_year(rules_dir, "us-az", 2026);

  HouseholdYear h;
  h.tax_year = 2026;
  h.filing = Filing{FilingStatus::Single, false};
  h.primary = Filer{Date{1975, 3, 1}};  // age 51
  h.income.wages = Money::dollars(70000);
  h.income.taxable_interest = Money::dollars(4000);
  h.income.us_government_interest = Money::dollars(4000);  // Treasury: subtracted in AZ
  h.income.tax_exempt_interest = Money::dollars(3000);     // $2,000 out-of-state + $1,000 in-state AZ
  h.income.tax_exempt_interest_wi_exempt = Money::dollars(1000);

  Trace trace;
  const Rules az_view{az_rs, trace};
  const HouseholdTaxes res = retiretier::household_taxes(Rules{fed_rs, trace}, &az_view, h);

  REQUIRE(res.state.has_value());
  const WisconsinTax& az = *res.state;
  // Federal AGI = $74,000; - $4,000 Treasury + $2,000 non-AZ muni = $72,000.
  CHECK(az.subtraction_us_government_interest == Money::dollars(4000));
  CHECK(az.addition_state_municipal_interest == Money::dollars(2000));
  CHECK(az.wisconsin_income == Money::dollars(72000));
  // 2026 Single standard deduction = $16,100; under 65 => $0 age-65 exemption.
  CHECK(az.standard_deduction == Money::dollars(16100));
  CHECK(az.exemptions == Money{});
  // Taxable = $72,000 - $16,100 = $55,900; 2.5% = $1,397.50.
  CHECK(az.taxable_income == Money::dollars(55900));
  CHECK(az.tax == Money::parse("1397.50"));

  CHECK(trace_has_rule(trace, "az.us_government_interest.exempt_fraction"));
  CHECK(trace_has_rule(trace, "az.municipal_interest.non_az_taxable_fraction"));
}

TEST_CASE("Arizona zero-income and below-deduction boundary produces $0 tax with citations", "[state_tax]") {
  const auto rules_dir = retiretier::test::rules_dir();
  const auto fed_rs = RuleSet::load_for_year(rules_dir, "us-federal", 2027);
  const auto az_rs = RuleSet::load_for_year(rules_dir, "us-az", 2027);

  HouseholdYear h;
  h.tax_year = 2027;
  h.filing = Filing{FilingStatus::Single, false};
  h.primary = Filer{Date{1960, 1, 1}};
  h.income.ira_distributions = Money::dollars(10000);  // below $16,600 + $2,100

  Trace trace;
  const Rules az_view{az_rs, trace};
  const HouseholdTaxes res = retiretier::household_taxes(Rules{fed_rs, trace}, &az_view, h);

  REQUIRE(res.state.has_value());
  CHECK(res.state->standard_deduction == Money::dollars(16600));
  CHECK(res.state->exemptions == Money::dollars(2100));
  CHECK(res.state->taxable_income == Money{});
  CHECK(res.state->tax == Money{});
  CHECK(trace_has_rule(trace, "az.income_tax.rate"));
  CHECK(trace_has_rule(trace, "az.standard_deduction.single"));
}

TEST_CASE("scenario comparison: synthetic retiree couple in WI vs AZ vs TN/FL/TX", "[state_tax][plan]") {
  const auto rules_dir = retiretier::test::rules_dir();
  const Plan wi_plan = retiretier::plan_from_json(synthetic_plan_json("us-wi"));
  const Plan az_plan = retiretier::plan_from_json(synthetic_plan_json("us-az"));
  const Plan tn_plan = retiretier::plan_from_json(synthetic_plan_json("us-tn"));
  const Plan fl_plan = retiretier::plan_from_json(synthetic_plan_json("us-fl"));
  const Plan tx_plan = retiretier::plan_from_json(synthetic_plan_json("us-tx"));

  const PlanResult wi_res = retiretier::run_plan(wi_plan, rules_dir);
  const PlanResult az_res = retiretier::run_plan(az_plan, rules_dir);
  const PlanResult tn_res = retiretier::run_plan(tn_plan, rules_dir);
  const PlanResult fl_res = retiretier::run_plan(fl_plan, rules_dir);
  const PlanResult tx_res = retiretier::run_plan(tx_plan, rules_dir);

  // Zero-tax states have $0 state tax and identical ending wealth.
  CHECK(tn_res.total_state == Money{});
  CHECK(fl_res.total_state == Money{});
  CHECK(tx_res.total_state == Money{});
  REQUIRE(tn_res.ending_after_tax.has_value());
  REQUIRE(az_res.ending_after_tax.has_value());
  REQUIRE(wi_res.ending_after_tax.has_value());
  CHECK(*tn_res.ending_after_tax == *fl_res.ending_after_tax);
  CHECK(*tn_res.ending_after_tax == *tx_res.ending_after_tax);

  // Arizona has positive state tax, lower than Wisconsin for this household,
  // and ending wealth sits between Wisconsin and the 0%-tax states.
  CHECK(az_res.total_state > Money{});
  CHECK(wi_res.total_state > az_res.total_state);
  CHECK(*tn_res.ending_after_tax > *az_res.ending_after_tax);
  CHECK(*az_res.ending_after_tax > *wi_res.ending_after_tax);

  // Citation explanations work cleanly for AZ and TN.
  const CitationCatalog catalog = retiretier::load_citation_catalog(rules_dir);
  const auto az_ex = retiretier::explain_year_metric(az_plan, az_res, 0, MetricKey::StateTax, catalog);
  CHECK(az_ex.formula_summary.find("Arizona") != std::string::npos);
  CHECK(!az_ex.citations.empty());

  const auto tn_ex = retiretier::explain_year_metric(tn_plan, tn_res, 0, MetricKey::StateTax, catalog);
  CHECK(tn_ex.formula_summary.find("Tennessee") != std::string::npos);
  CHECK(!tn_ex.citations.empty());

  // HTML comparison report renders state names with zero network loads.
  const std::vector<NamedPlan> named = {{"Stay in WI", wi_plan}, {"Move to AZ", az_plan}, {"Move to TN", tn_plan}};
  const std::vector<PlanResult> results = {wi_res, az_res, tn_res};
  const std::string html = retiretier::report_html(retiretier::report_data(named, results));
  CHECK(html.find("Wisconsin") != std::string::npos);
  CHECK(html.find("Arizona") != std::string::npos);
  CHECK(html.find("Tennessee") != std::string::npos);
}

TEST_CASE("plan validation rejects unsupported states and WI-only options on non-WI states", "[state_tax][plan]") {
  CHECK_THROWS_AS(retiretier::plan_from_json(synthetic_plan_json("us-ca")), std::invalid_argument);
  CHECK_THROWS_AS(retiretier::plan_from_json(synthetic_plan_json("us-il")), std::invalid_argument);

  auto bad_wi_credits = synthetic_plan_json("us-az");
  bad_wi_credits["wisconsin_credits"] = {{"rent", "12000"}};
  CHECK_THROWS_AS(retiretier::plan_from_json(bad_wi_credits), std::invalid_argument);

  auto bad_wi_mortgage = synthetic_plan_json("us-tn");
  bad_wi_mortgage["deductions"] = {{"wi_mortgage_interest", "5000"}};
  CHECK_THROWS_AS(retiretier::plan_from_json(bad_wi_mortgage), std::invalid_argument);
}
