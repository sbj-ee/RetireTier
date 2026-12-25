#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/plan.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// Summary of one jurisdiction's rule files under a rules/ directory.
struct RulePackInfo {
  std::string jurisdiction;
  std::vector<int> published_years;
  std::vector<int> partial_years;
  std::vector<int> pending_years;
  std::vector<int> all_years;
  int earliest_published_year = 0;
  int latest_published_year = 0;
  std::string latest_status;          // published | partial | pending | provisional | ...
  std::string status_note;            // status_note from latest or pending file, if any
  std::string latest_retrieved_date;  // newest YYYY-MM-DD retrieved date across references
  int rule_count = 0;                 // rules in latest published/usable year
  int reference_count = 0;            // unique references in latest published/usable year
  bool has_stale_reference = false;   // any reference marked stale or superseded
};

enum class RuleWarningKind {
  PlanStartsPastLatestRules,
  RulesOlderThanReferenceYear,
  PendingRuleYear,
  ProvisionalOrPartialRules,
  StaleVerificationDate,
  SupersededOrStaleReference,
};

struct RuleWarning {
  RuleWarningKind kind = RuleWarningKind::RulesOlderThanReferenceYear;
  std::string jurisdiction;
  int rule_year = 0;
  std::string message;
};

struct RuleFreshnessOptions {
  // Reference calendar year for freshness checks; 0 uses current local year.
  int reference_year = 0;
  // Optional YYYY-MM-DD reference date; empty uses today (when reference_year == 0)
  // or "<reference_year>-06-30" (when reference_year > 0) for deterministic tests.
  std::string reference_date;
  // Maximum age in months for a rule pack's latest verification (retrieved) date.
  int max_verification_age_months = 18;
  // Optional plan context to detect plans starting past the latest rules or
  // touching pending rule years.
  std::optional<int> plan_start_year;
  std::optional<int> plan_end_year;
  std::string plan_state;  // e.g. "us-wi", empty for federal-only or all packs
};

struct RuleFreshnessSummary {
  std::vector<RulePackInfo> packs;
  std::vector<RuleWarning> warnings;
  int reference_year = 0;
  std::string reference_date;

  bool has_warnings() const { return !warnings.empty(); }

  // Concise label for a status bar, e.g. "Rules: US 2026-2027 · WI 2026"
  // or "Rules: US 2026-2027 · WI 2026 (stale)".
  // The only warnings are for years the agency or RetireTier has yet to add:
  // expected each year, not a fault.
  bool only_pending_years() const;
  std::string status_bar_text(const std::string& plan_state = "") const;

  nlohmann::json to_json() const;
};

// Inspects <rules_dir>/<jurisdiction>/<year>.json offline and produces a
// structured rule-pack inventory and any stale-rule warnings.
RuleFreshnessSummary assess_rule_freshness(const std::filesystem::path& rules_dir,
                                           const RuleFreshnessOptions& options = {});

// One official citation loaded from a rules JSON file, enriched with topic
// and the rule_ids that cite it.
struct CitationEntry {
  std::string jurisdiction;
  int tax_year = 0;
  std::string ref_id;
  std::string source_type;
  std::string topic;
  std::string title;
  std::string document_id;
  std::string publisher;
  std::string url;
  std::string locator;
  std::string published;
  std::string retrieved;
  std::string status;
  std::vector<std::string> rule_ids;
};

// All rule packs and official citations loaded offline from a rules/ directory.
struct CitationCatalog {
  std::vector<RulePackInfo> packs;
  std::vector<CitationEntry> entries;

  std::vector<std::string> jurisdictions() const;
  std::vector<std::string> topics() const;

  // Case-insensitive substring search across title, document_id, publisher,
  // ref_id, locator, topic, and citing rule_ids, with optional exact filters
  // on jurisdiction and topic.
  std::vector<const CitationEntry*> filter(const std::string& query,
                                           const std::string& jurisdiction = "",
                                           const std::string& topic = "") const;

  const CitationEntry* find(const std::string& jurisdiction, int tax_year,
                            const std::string& ref_id) const;

  // Returns unique citations in jurisdiction for tax_year (falling back to
  // the nearest earlier available year if tax_year is projected) whose
  // citing rule_ids match any of prefixes.
  std::vector<CitationEntry> for_rule_prefixes(const std::string& jurisdiction, int tax_year,
                                               const std::vector<std::string>& prefixes) const;
};

CitationCatalog load_citation_catalog(const std::filesystem::path& rules_dir);

// Calculated metrics that support click-to-explain breakdowns and citations.
enum class MetricKey {
  FederalTax,
  StateTax,
  PayrollTax,
  EarlyWithdrawalPenalty,
  Irmaa,
  TotalTax,
  Agi,
  Rmd,
  Qcd,
  Withdrawal,
  Conversion,
  SocialSecurity,
  PremiumCredit,
  HealthPremiums,
  Spending,
  CashEnd,
  Unfunded,
  Dividends,
  BrokerageSale,
  RealizedGain,
  BrokerageEnd,
  TraditionalEnd,
  RothEnd,
  AfterTaxValue,
  SummaryEndingValue,
  SummaryLifetimeTax,
  SummarySpending,
  SummaryEndingBalances,
  SummaryHeirEstate,
};

struct ExplanationStep {
  std::string label;
  std::string value;
  std::string detail;
};

struct CalculationExplanation {
  MetricKey metric = MetricKey::FederalTax;
  std::string title;
  std::string formatted_value;
  int year = 0;  // 0 for plan-wide summary metrics
  std::string rule_year_note;
  std::string formula_summary;
  std::vector<ExplanationStep> steps;
  std::vector<CitationEntry> citations;
};

// Maps a Year-by-year table column header to its MetricKey, if explainable.
std::optional<MetricKey> metric_key_from_column_header(const std::string& header);

// Builds a plain-English calculation breakdown and official citations for a
// single calculated metric in one plan year.
CalculationExplanation explain_year_metric(const Plan& plan, const PlanResult& result,
                                           std::size_t year_index, MetricKey metric,
                                           const CitationCatalog& catalog);

// Builds a plain-English calculation breakdown and official citations for a
// plan-wide summary metric.
CalculationExplanation explain_summary_metric(const Plan& plan, const PlanResult& result,
                                              MetricKey metric,
                                              const CitationCatalog& catalog);

}  // namespace retiretier
