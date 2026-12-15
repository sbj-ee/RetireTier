#pragma once

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

#include "retiretier/filing.hpp"
#include "retiretier/rules.hpp"

namespace retiretier::test {

inline std::filesystem::path source_dir() { return RETIRETIER_SOURCE_DIR; }
inline std::filesystem::path rules_dir() { return source_dir() / "rules"; }

inline const RuleSet& federal_2026() {
  static const RuleSet rs = RuleSet::load_file(rules_dir() / "us-federal" / "2026.json");
  return rs;
}

inline const RuleSet& federal_2027() {
  static const RuleSet rs = RuleSet::load_file(rules_dir() / "us-federal" / "2027.json");
  return rs;
}

// Fixtures name a threshold column; map it to a Filing that selects it.
inline Filing filing_for_column(const std::string& column) {
  if (column == "joint") return Filing{FilingStatus::MarriedJoint, false};
  if (column == "individual") return Filing{FilingStatus::Single, false};
  if (column == "mfs_lived_with_spouse") return Filing{FilingStatus::MarriedSeparate, true};
  throw std::invalid_argument("bad filing column " + column);
}

inline const Filing kJoint{FilingStatus::MarriedJoint, false};
inline const Filing kIndividual{FilingStatus::Single, false};
inline const Filing kMfsTogether{FilingStatus::MarriedSeparate, true};

inline nlohmann::json read_json(const std::filesystem::path& p) {
  std::ifstream in(p);
  return nlohmann::json::parse(in);
}

}  // namespace retiretier::test
