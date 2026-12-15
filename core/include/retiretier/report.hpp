#pragma once

#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/claiming.hpp"
#include "retiretier/plan.hpp"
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
};

// Everything a report shows, as JSON: the plans (the first is the base) with
// their year-by-year results, and the stress test and claiming comparison if
// run. Money is in whole cents (integers), so nothing is rounded twice. See
// docs/report.md.
nlohmann::json report_data(const std::vector<NamedPlan>& plans, const std::vector<PlanResult>& results,
                           const ReportStress* stress = nullptr, const ReportClaiming* claiming = nullptr);

// One self-contained HTML page showing the data: no network access, no
// external files. The data is embedded as JSON with every '<' escaped, so
// names in the plan cannot end the script element.
std::string report_html(const nlohmann::json& data);

}  // namespace retiretier
