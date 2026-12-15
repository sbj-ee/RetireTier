#pragma once

#include <filesystem>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "tierline/rules.hpp"

namespace tierline::test {

inline std::filesystem::path source_dir() { return TIERLINE_SOURCE_DIR; }
inline std::filesystem::path rules_dir() { return source_dir() / "rules"; }

inline const RuleSet& federal_2026() {
  static const RuleSet rs = RuleSet::load_file(rules_dir() / "us-federal" / "2026.json");
  return rs;
}

inline const RuleSet& federal_2027() {
  static const RuleSet rs = RuleSet::load_file(rules_dir() / "us-federal" / "2027.json");
  return rs;
}

inline nlohmann::json read_json(const std::filesystem::path& p) {
  std::ifstream in(p);
  return nlohmann::json::parse(in);
}

}  // namespace tierline::test
