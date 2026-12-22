#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"

namespace retiretier {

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

// One row of a rate schedule (tax brackets): the rate from `start` up.
struct Bracket {
  Money start;   // taxable income at which this rate begins
  Decimal rate;  // marginal rate
};
using Schedule = std::vector<Bracket>;

struct Rule {
  std::string rule_id;
  nlohmann::json value;  // decimal string, or a table (array / object)
  std::string unit;
  int effective_year = 0;
  std::string kind;  // published | statutory | projected
  // How the value moves in a year with no published file: "none",
  // "not_projected", or an index spec / array of specs (see projection.hpp).
  nlohmann::json indexing;
  std::optional<int> effective_through;  // last tax year the rule applies
  std::string method;                    // how a projected value was made
  std::vector<std::string> refs;
  std::string locator;  // optional, overrides the reference locator
  std::string note;

  // `value` parsed once, when the rule set is built (see prepare_rule), so
  // a lookup does not parse text: the scalar as a Decimal, a usd scalar as
  // Money, and a valid rate schedule ([{"over", "rate"}, ...], strictly
  // ascending from 0). Empty when the value is not that kind or does not
  // parse; lookups then read `value` and report the problem.
  std::optional<Decimal> parsed_decimal;
  std::optional<Money> parsed_money;
  std::optional<Schedule> parsed_schedule;
};

// Fills a rule's parsed values from `value`. Call after setting or changing
// value or unit.
void prepare_rule(Rule& rule);

// One rule lookup, recorded so a result can explain its provenance.
struct RuleUse {
  std::string rule_id;
  std::vector<std::string> refs;
  std::string kind;          // published | statutory | projected
  std::string method;        // projected values only: how they were made
  int effective_year = 0;    // the rule's own effective_year
  std::string jurisdiction;  // of the rule set the value came from
  int rules_tax_year = 0;    // tax year of that rule set
  bool stale = false;        // that rule set stands in for a pending year
};

// The rules one calculation depended on. A Trace belongs to a calculation,
// not to the rules: create one per result you want to explain, pass it in
// through a Rules view, and read it afterwards. A rule looked up again from
// the same rule set is kept once, in first-use order; the same rule from
// two different years is two entries.
class Trace {
 public:
  void record(RuleUse use);
  const std::vector<RuleUse>& uses() const { return uses_; }
  bool empty() const { return uses_.empty(); }
  bool any_stale() const;
  bool any_projected() const;
  void clear();

 private:
  std::vector<RuleUse> uses_;
  std::set<std::tuple<std::string, int, std::string>> seen_;  // jurisdiction, tax year, rule_id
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

struct ProjectionAssumptions;  // projection.hpp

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
  // Set when this rule set was projected (status "projected") from an
  // earlier published one; see projection.hpp.
  std::optional<int> projected_from() const { return projected_from_; }
  const std::string& stale_reason() const { return stale_reason_; }

  bool has(const std::string& rule_id) const;
  // Untraced lookup, for tooling (validation, reports). Calculations read
  // rules through a Rules view, which records what they used.
  const Rule* find(const std::string& rule_id) const;
  // Rules a projected set deliberately left out (expired, or not
  // projectable), with the reason; lookups of these fail with that reason.
  const std::map<std::string, std::string>& omitted() const { return omitted_; }
  // True if the rule was left out because its effective_through year has
  // passed: the provision is no longer law, as opposed to missing data.
  bool expired(const std::string& rule_id) const { return expired_.count(rule_id) != 0; }

  const Reference& reference(const std::string& ref_id) const;
  const std::map<std::string, Rule>& rules() const { return rules_; }
  const std::map<std::string, Reference>& references() const { return references_; }

 private:
  friend RuleSet project_rules(const RuleSet& base, int year, const ProjectionAssumptions& assumptions);
  friend RuleSet resolve_rules(const std::filesystem::path& rules_dir, const std::string& jurisdiction, int year,
                               const ProjectionAssumptions& assumptions);
  friend class RulesCache;

  std::string origin_;
  std::string jurisdiction_;
  int tax_year_ = 0;
  std::string status_;
  std::string status_note_;
  bool stale_ = false;
  std::string stale_reason_;
  std::optional<int> fallback_year_;
  std::optional<int> projected_from_;
  std::map<std::string, Rule> rules_;
  std::map<std::string, std::string> omitted_;
  std::set<std::string> expired_;
  std::map<std::string, Reference> references_;
};

// What a calculation reads rules through: an immutable RuleSet plus the
// Trace that records each lookup. Two pointers; pass it by value. The
// RuleSet and Trace must outlive the view.
//
//   Trace trace;
//   const Money tax = income_tax(Rules{rule_set, trace}, status, income);
//   for (const RuleUse& u : trace.uses()) ...
//
// Rules::untraced(rule_set) gives a view that records nothing; it is
// spelled out so a missing trace is a visible choice.
class Rules {
 public:
  Rules(const RuleSet& set, Trace& trace) : set_(&set), trace_(&trace) {}
  Rules(const RuleSet&& set, Trace& trace) = delete;  // would dangle
  static Rules untraced(const RuleSet& set) { return Rules(set, nullptr); }
  static Rules untraced(const RuleSet&& set) = delete;

  const RuleSet& set() const { return *set_; }
  Trace* trace() const { return trace_; }
  const std::string& jurisdiction() const { return set_->jurisdiction(); }
  int tax_year() const { return set_->tax_year(); }
  bool has(const std::string& rule_id) const { return set_->has(rule_id); }
  bool expired(const std::string& rule_id) const { return set_->expired(rule_id); }

  // Each of these records a RuleUse in the trace (if any). Throws
  // RulesError for a missing rule or a value of the wrong unit.
  const Rule& get(const std::string& rule_id) const;
  Money money(const std::string& rule_id) const;
  Decimal decimal(const std::string& rule_id) const;
  std::int64_t integer(const std::string& rule_id) const;
  const nlohmann::json& table(const std::string& rule_id) const;

 private:
  Rules(const RuleSet& set, Trace* trace) : set_(&set), trace_(trace) {}
  const RuleSet* set_;
  Trace* trace_;
};

}  // namespace retiretier
