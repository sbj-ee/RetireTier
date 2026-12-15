#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "tierline/decimal.hpp"
#include "tierline/money.hpp"

namespace tierline {

// Where a rule value came from. Every rule must cite at least one.
struct Reference {
  std::string ref_id;
  std::string source_type;  // see kSourceTypes
  std::string title;
  std::string document_id;
  std::string publisher;
  std::string url;
  int effective_tax_year = 0;
  std::string published;  // optional, YYYY-MM-DD
  std::string retrieved;  // YYYY-MM-DD
  std::string locator;    // page / section / table
  std::string content_sha256;  // optional
  std::string archive_url;     // optional
  std::string status;          // optional: current | superseded | stale
};

struct Rule {
  std::string rule_id;
  nlohmann::json value;  // decimal string, or a table (array / object)
  std::string unit;
  int effective_year = 0;
  std::string kind;  // published | statutory | projected
  std::vector<std::string> refs;
  std::string locator;  // optional, overrides the reference locator
  std::string note;
};

// One rule lookup, recorded so a result can explain its provenance.
struct RuleUse {
  std::string rule_id;
  std::vector<std::string> refs;
};

class RulesError : public std::runtime_error {
 public:
  explicit RulesError(const std::string& what, std::vector<std::string> problems = {})
      : std::runtime_error(what), problems_(std::move(problems)) {}
  const std::vector<std::string>& problems() const { return problems_; }

 private:
  std::vector<std::string> problems_;
};

// Returns every problem found in a rules document (empty means valid).
// The key guarantee: a rule with no reference, or a reference missing a
// required field, is a validation failure.
std::vector<std::string> validate_rules_json(const nlohmann::json& doc);

class RuleSet {
 public:
  static RuleSet from_json(const nlohmann::json& doc, std::string origin = "<memory>");
  static RuleSet load_file(const std::filesystem::path& path);
  // Loads <rules_dir>/<jurisdiction>/<year>.json. If that file is pending
  // (published values not out yet), loads its declared fallback year and
  // marks the result stale. Throws RulesError if a file's jurisdiction or
  // tax_year disagrees with its path, or if the fallback is not an earlier,
  // non-pending year.
  static RuleSet load_for_year(const std::filesystem::path& rules_dir,
                               const std::string& jurisdiction, int year);

  const std::string& jurisdiction() const { return jurisdiction_; }
  int tax_year() const { return tax_year_; }
  const std::string& status() const { return status_; }
  const std::string& status_note() const { return status_note_; }
  const std::string& origin() const { return origin_; }
  bool stale() const { return stale_; }
  const std::string& stale_reason() const { return stale_reason_; }

  bool has(const std::string& rule_id) const;
  const Rule& get(const std::string& rule_id) const;  // records a RuleUse
  Money money(const std::string& rule_id) const;
  Decimal decimal(const std::string& rule_id) const;
  std::int64_t integer(const std::string& rule_id) const;
  const nlohmann::json& table(const std::string& rule_id) const;

  const Reference& reference(const std::string& ref_id) const;
  const std::map<std::string, Rule>& rules() const { return rules_; }
  const std::map<std::string, Reference>& references() const { return references_; }

  const std::vector<RuleUse>& uses() const { return uses_; }
  void clear_uses() const { uses_.clear(); }

 private:
  std::string origin_;
  std::string jurisdiction_;
  int tax_year_ = 0;
  std::string status_;
  std::string status_note_;
  bool stale_ = false;
  std::string stale_reason_;
  std::optional<int> fallback_year_;
  std::map<std::string, Rule> rules_;
  std::map<std::string, Reference> references_;
  mutable std::vector<RuleUse> uses_;
};

}  // namespace tierline
