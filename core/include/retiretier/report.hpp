#pragma once

#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/claiming.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/strategy_search.hpp"
#include "retiretier/stress.hpp"

namespace retiretier {

// A stress test to include in a report: what was run and its results.
struct ReportStress {
  StressSpec spec;
  int history_first_year = 0;  // the return history drawn from
  int history_last_year = 0;
  StressResult result;
};

// A claiming-age comparison of the first plan to include in a report.
struct ReportClaiming {
  ClaimingSpec spec;
  ClaimingResult result;
  std::optional<ClaimingResult> real_result;  // the same in start-year dollars, for the report's toggle
  std::optional<SurvivorAges> survivor;       // for a survivor: own claiming age by survivor age
  std::optional<SurvivorAges> real_survivor;
};

// A strategy search of the first plan to include in a report.
struct ReportSearch {
  SearchResult result;
  std::optional<SearchResult> real_result;  // the same in start-year dollars, for the report's toggle
};

// Everything a report shows, as JSON: the plans (the first is the base) with
// their year-by-year results, and the stress test and claiming comparison if
// run. Money is in whole cents (integers), so nothing is rounded twice. With
// a non-zero inflation, "real" holds the plans (and the claiming comparison,
// if it has a real_result) again in start-year dollars (real_dollars.hpp).
// See docs/report.md.
nlohmann::json report_data(const std::vector<NamedPlan>& plans, const std::vector<PlanResult>& results,
                           const ReportStress* stress = nullptr, const ReportClaiming* claiming = nullptr,
                           const std::optional<Decimal>& inflation = std::nullopt,
                           const ReportSearch* search = nullptr);

// One self-contained HTML page showing the data: no network access, no
// external files. The data is embedded as JSON with every '<' escaped, so
// names in the plan cannot end the script element.
std::string report_html(const nlohmann::json& data);

// One plan and its results, as in report_data's "plans" entries: each year
// with its MAGI ("magi", IRMAA MAGI: AGI + tax-exempt interest) and IRMAA
// tier ("irmaa_tier", null when unknown), the totals and ending balances.
// Money is in whole cents. The result is written as it is given: convert it
// first for real dollars.
nlohmann::json plan_result_json(const NamedPlan& plan, const PlanResult& result);

}  // namespace retiretier
