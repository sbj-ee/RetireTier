#pragma once

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/money.hpp"
#include "retiretier/plan.hpp"

namespace retiretier {

enum class SankeyColumn {
  Source,  // Left column: inflows
  Hub,     // Center column: total household cashflow
  Use,     // Right column: outflows
};

struct SankeyNode {
  std::string id;
  std::string label;
  SankeyColumn column = SankeyColumn::Source;
  Money amount;
};

struct SankeyFlow {
  std::string from;
  std::string to;
  Money amount;
};

// Balanced 3-column (Sources -> Household cashflow -> Uses) Sankey diagram
// for a single simulated plan year, in integer cents.
struct CashflowSankey {
  int year = 0;
  Money total;  // equals source_total() == use_total()
  std::vector<SankeyNode> sources;
  SankeyNode hub;
  std::vector<SankeyNode> uses;
  std::vector<SankeyFlow> flows;

  bool empty() const { return total <= Money{}; }
  Money source_total() const;
  Money use_total() const;
};

// Builds a balanced CashflowSankey for one PlanYear in integer cents. Works
// identically on nominal PlanYear values and real-dollar PlanYear values
// produced by to_start_year_dollars() / to_base_year_dollars(). Zero-amount
// nodes and flows are omitted.
CashflowSankey build_year_sankey(const PlanYear& year);

// Serializes a CashflowSankey to JSON (integer cents) for reports and tests.
nlohmann::json sankey_to_json(const CashflowSankey& sankey);

}  // namespace retiretier
