#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

#include "retiretier/citations.hpp"
#include "retiretier/plan.hpp"

namespace {

std::filesystem::path repo_rules_dir() {
  return std::filesystem::path(RETIRETIER_SOURCE_DIR) / "rules";
}

retiretier::Plan make_synthetic_plan(int start_year, int end_year, const std::string& state = "us-wi") {
  nlohmann::json doc = {
      {"start_year", start_year},
      {"end_year", end_year},
      {"filing_status", "mfj"},
      {"state", state},
      {"investment_return", "0.05"},
      {"spending", "80000"},
      {"spending_growth", "0.025"},
      {"cash_balance", "50000"},
      {"cash_return", "0.03"},
      {"ending_traditional_tax_rate", "0.22"},
      {"magi_history",
       {{std::to_string(start_year - 2), {{"magi", "190000"}, {"filing_status", "mfj"}}},
        {std::to_string(start_year - 1), {{"magi", "200000"}, {"filing_status", "mfj"}}}}},
      {"people",
       {{{"name", "Alex"},
         {"birth_date", "1953-04-15"},
         {"traditional_balance", "600000"},
         {"roth_balance", "100000"},
         {"social_security_annual", "32000"},
         {"social_security_start_year", start_year},
         {"wages", {{std::to_string(start_year), "45000"}}}},
        {{"name", "Jordan"},
         {"birth_date", "1956-08-20"},
         {"traditional_balance", "400000"},
         {"roth_balance", "80000"},
         {"social_security_annual", "24000"},
         {"social_security_start_year", start_year + 1}}}},
      {"conversions", {{"strategy", "fill_bracket"}, {"fill_rate", "0.22"}}},
  };
  if (state.empty()) doc.erase("state");
  return retiretier::plan_from_json(doc);
}

struct TempRulesDir {
  std::filesystem::path dir;
  explicit TempRulesDir(const std::string& suffix) {
    dir = std::filesystem::temp_directory_path() / ("retiretier_cit_test_" + suffix);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "us-federal");
  }
  ~TempRulesDir() {
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
  }
};

}  // namespace

TEST_CASE("Rule freshness reports fresh rules with no warnings for 2026 federal plan", "[citations][freshness]") {
  retiretier::RuleFreshnessOptions opts;
  opts.reference_year = 2026;
  opts.reference_date = "2026-12-20";
  opts.plan_start_year = 2026;
  opts.plan_end_year = 2027;
  opts.plan_state = "";  // federal-only

  const auto summary = retiretier::assess_rule_freshness(repo_rules_dir(), opts);
  REQUIRE(!summary.packs.empty());
  CHECK(!summary.has_warnings());
  const std::string bar = summary.status_bar_text();
  CHECK(bar.find("US 2026") != std::string::npos);
  CHECK(bar.find("(stale)") == std::string::npos);
}

TEST_CASE("Rule freshness warns when plan starts past latest rule year", "[citations][freshness]") {
  retiretier::RuleFreshnessOptions opts;
  opts.reference_year = 2026;
  opts.reference_date = "2026-12-20";
  opts.plan_start_year = 2030;
  opts.plan_end_year = 2035;
  opts.plan_state = "us-wi";

  const auto summary = retiretier::assess_rule_freshness(repo_rules_dir(), opts);
  REQUIRE(summary.has_warnings());
  bool saw_past_latest = false;
  for (const auto& w : summary.warnings) {
    if (w.kind == retiretier::RuleWarningKind::PlanStartsPastLatestRules) saw_past_latest = true;
  }
  CHECK(saw_past_latest);
  CHECK(summary.status_bar_text("us-wi").find("(stale)") != std::string::npos);
}

TEST_CASE("Rule freshness warns when reference year is newer than loaded rules or verification date is stale",
          "[citations][freshness]") {
  retiretier::RuleFreshnessOptions opts;
  opts.reference_year = 2029;
  opts.reference_date = "2029-06-30";

  const auto summary = retiretier::assess_rule_freshness(repo_rules_dir(), opts);
  REQUIRE(summary.has_warnings());
  bool saw_older = false;
  bool saw_stale_date = false;
  for (const auto& w : summary.warnings) {
    if (w.kind == retiretier::RuleWarningKind::RulesOlderThanReferenceYear) saw_older = true;
    if (w.kind == retiretier::RuleWarningKind::StaleVerificationDate) saw_stale_date = true;
  }
  CHECK(saw_older);
  CHECK(saw_stale_date);
}

TEST_CASE("Rule freshness warns on pending Wisconsin 2027 rule year when plan spans 2027", "[citations][freshness]") {
  retiretier::RuleFreshnessOptions opts;
  opts.reference_year = 2026;
  opts.reference_date = "2026-12-20";
  opts.plan_start_year = 2026;
  opts.plan_end_year = 2028;
  opts.plan_state = "us-wi";

  const auto summary = retiretier::assess_rule_freshness(repo_rules_dir(), opts);
  REQUIRE(summary.has_warnings());
  bool saw_pending = false;
  for (const auto& w : summary.warnings) {
    if (w.kind == retiretier::RuleWarningKind::PendingRuleYear && w.jurisdiction == "us-wi" && w.rule_year == 2027) {
      saw_pending = true;
    }
  }
  CHECK(saw_pending);
}

TEST_CASE("Rule freshness warns on provisional/partial-only pack and stale reference status", "[citations][freshness]") {
  TempRulesDir tmp("provisional");
  nlohmann::json doc = {
      {"jurisdiction", "us-federal"},
      {"tax_year", 2026},
      {"status", "partial"},
      {"status_note", "Synthetic partial test pack"},
      {"rules", nlohmann::json::array()},
      {"references",
       {{"test-ref-1",
         {{"ref_id", "test-ref-1"},
          {"source_type", "statute"},
          {"title", "Synthetic Test Statute"},
          {"document_id", "IRC 1"},
          {"publisher", "Test"},
          {"url", "https://example.com/statute"},
          {"effective_tax_year", 2026},
          {"retrieved", "2026-12-01"},
          {"locator", "Section 1"},
          {"status", "stale"}}}}},
  };
  std::ofstream(tmp.dir / "us-federal" / "2026.json") << doc.dump(2);

  retiretier::RuleFreshnessOptions opts;
  opts.reference_year = 2026;
  opts.reference_date = "2026-12-20";
  const auto summary = retiretier::assess_rule_freshness(tmp.dir, opts);
  REQUIRE(summary.has_warnings());
  bool saw_prov = false;
  bool saw_stale_ref = false;
  for (const auto& w : summary.warnings) {
    if (w.kind == retiretier::RuleWarningKind::ProvisionalOrPartialRules) saw_prov = true;
    if (w.kind == retiretier::RuleWarningKind::SupersededOrStaleReference) saw_stale_ref = true;
  }
  CHECK(saw_prov);
  CHECK(saw_stale_ref);
}

TEST_CASE("Citation catalog loads official citations from rules/ and filters cleanly", "[citations][catalog]") {
  const auto catalog = retiretier::load_citation_catalog(repo_rules_dir());
  REQUIRE(catalog.packs.size() >= 2);
  REQUIRE(catalog.entries.size() > 50);

  const auto irmaa_matches = catalog.filter("IRMAA", "us-federal");
  REQUIRE(!irmaa_matches.empty());
  for (const auto* e : irmaa_matches) {
    CHECK(e->jurisdiction == "us-federal");
  }

  const auto wi_matches = catalog.filter("", "us-wi", "Wisconsin State Tax");
  REQUIRE(!wi_matches.empty());
  for (const auto* e : wi_matches) {
    CHECK(e->jurisdiction == "us-wi");
    CHECK(e->topic == "Wisconsin State Tax");
  }

  const auto* rp = catalog.find("us-federal", 2026, "irs-rp-2025-32");
  REQUIRE(rp != nullptr);
  CHECK(!rp->url.empty());
  CHECK(!rp->rule_ids.empty());
}

TEST_CASE("Calculation explanations include real year numbers, rule year, and official citations",
          "[citations][explain]") {
  const auto catalog = retiretier::load_citation_catalog(repo_rules_dir());
  const auto plan = make_synthetic_plan(2026, 2032, "us-wi");
  const auto result = retiretier::run_plan(plan, repo_rules_dir());
  REQUIRE(result.years.size() == 7);

  // Federal tax in 2026
  const auto fed = retiretier::explain_year_metric(plan, result, 0, retiretier::MetricKey::FederalTax, catalog);
  CHECK(fed.year == 2026);
  CHECK(fed.rule_year_note.find("2026") != std::string::npos);
  CHECK(!fed.steps.empty());
  CHECK(!fed.citations.empty());

  // State tax (Wisconsin) in 2026
  const auto wi = retiretier::explain_year_metric(plan, result, 0, retiretier::MetricKey::StateTax, catalog);
  CHECK(wi.year == 2026);
  CHECK(!wi.steps.empty());
  CHECK(!wi.citations.empty());

  // Payroll tax in 2026 (working year)
  const auto payroll = retiretier::explain_year_metric(plan, result, 0, retiretier::MetricKey::PayrollTax, catalog);
  CHECK(payroll.year == 2026);
  CHECK(payroll.formatted_value != "$0");
  CHECK(!payroll.citations.empty());

  // IRMAA in 2026
  const auto irmaa = retiretier::explain_year_metric(plan, result, 0, retiretier::MetricKey::Irmaa, catalog);
  CHECK(irmaa.year == 2026);
  CHECK(!irmaa.citations.empty());

  // RMD in 2031 (projected rule year)
  const auto rmd = retiretier::explain_year_metric(plan, result, 5, retiretier::MetricKey::Rmd, catalog);
  CHECK(rmd.year == 2031);
  CHECK(rmd.rule_year_note.find("projected") != std::string::npos);
  CHECK(!rmd.citations.empty());

  // Social Security
  const auto ss = retiretier::explain_year_metric(plan, result, 0, retiretier::MetricKey::SocialSecurity, catalog);
  CHECK(!ss.citations.empty());

  // Total tax
  const auto tot = retiretier::explain_year_metric(plan, result, 0, retiretier::MetricKey::TotalTax, catalog);
  CHECK(tot.steps.size() >= 5);
  CHECK(!tot.citations.empty());

  // Summary metrics
  const auto sum_tax = retiretier::explain_summary_metric(plan, result, retiretier::MetricKey::SummaryLifetimeTax, catalog);
  CHECK(sum_tax.year == 0);
  CHECK(!sum_tax.citations.empty());
  CHECK(!sum_tax.steps.empty());

  const auto sum_val = retiretier::explain_summary_metric(plan, result, retiretier::MetricKey::SummaryEndingValue, catalog);
  CHECK(!sum_val.formatted_value.empty());
  CHECK(!sum_val.steps.empty());

  // Column header mapping
  CHECK(retiretier::metric_key_from_column_header("Federal") == retiretier::MetricKey::FederalTax);
  CHECK(retiretier::metric_key_from_column_header("Payroll") == retiretier::MetricKey::PayrollTax);
  CHECK(retiretier::metric_key_from_column_header("Total tax") == retiretier::MetricKey::TotalTax);
  CHECK(!retiretier::metric_key_from_column_header("Year").has_value());
}
