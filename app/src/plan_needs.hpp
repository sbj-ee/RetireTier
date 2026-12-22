#pragma once

#include <QString>
#include <vector>

#include <nlohmann/json.hpp>

namespace retiretier::app {

// A field that another one depends on: filling a tax bracket needs the
// bracket, a PIA needs a claiming age. The core checks these when it reads a
// plan; this list lets the form point at the fields instead.
struct PlanNeed {
  QString key;    // the field needed, as PlanEditor names it, e.g. "conversions/fill_rate"
  QString cause;  // the field that needs it, e.g. "conversions/strategy"
  bool clear = false;  // the field must be empty instead
  bool met = false;
};

// What the plan's own values call for, met or not, each field once.
std::vector<PlanNeed> plan_needs(const nlohmann::json& plan);

// True if the field appears in any of the rules, as a cause or a need.
bool in_plan_needs(const QString& key);

}  // namespace retiretier::app
