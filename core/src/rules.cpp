#include "tierline/rules.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <set>
#include <sstream>

#include "tierline/date.hpp"

namespace tierline {
namespace {

using nlohmann::json;

constexpr std::array<const char*, 15> kSourceTypes = {
    "irs_publication", "irs_rev_proc",   "irs_news_release", "irs_form_instructions",
    "irs_bulletin",    "irc_section",    "cfr",              "cms_notice",
    "cms_fact_sheet",  "ssa_notice",     "ssa_poms",         "ssa_web",
    "medicare_gov",    "wi_dor_document", "other_official"};
constexpr std::array<const char*, 8> kUnits = {"usd", "rate", "decimal", "integer",
                                               "age", "table", "enum", "years"};
constexpr std::array<const char*, 3> kKinds = {"published", "statutory", "projected"};
constexpr std::array<const char*, 3> kStatuses = {"published", "partial", "pending"};

template <std::size_t N>
bool one_of(const std::string& s, const std::array<const char*, N>& set) {
  return std::any_of(set.begin(), set.end(), [&](const char* x) { return s == x; });
}

bool is_iso_date(const json& v) {
  if (!v.is_string()) return false;
  try {
    (void)Date::parse(v.get<std::string>());
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

bool nonempty_string(const json& obj, const char* key) {
  return obj.contains(key) && obj[key].is_string() && !obj[key].get<std::string>().empty();
}

bool is_https(const json& v) {
  return v.is_string() && v.get<std::string>().rfind("https://", 0) == 0 &&
         v.get<std::string>().size() > 8;
}

bool is_hex64(const json& v) {
  if (!v.is_string()) return false;
  const auto s = v.get<std::string>();
  return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) {
           return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
         });
}

bool parses_as_decimal(const json& v) {
  if (!v.is_string()) return false;
  try {
    (void)Decimal::parse(v.get<std::string>());
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

void validate_reference(const std::string& key, const json& r, std::vector<std::string>& out) {
  const std::string where = "reference '" + key + "': ";
  if (!r.is_object()) {
    out.push_back(where + "must be an object");
    return;
  }
  for (const char* f : {"ref_id", "source_type", "title", "document_id", "publisher", "url",
                        "retrieved", "locator"}) {
    if (!nonempty_string(r, f)) out.push_back(where + "missing required field '" + f + "'");
  }
  if (nonempty_string(r, "ref_id") && r["ref_id"].get<std::string>() != key) {
    out.push_back(where + "ref_id does not match its key");
  }
  if (nonempty_string(r, "source_type") && !one_of(r["source_type"].get<std::string>(), kSourceTypes)) {
    out.push_back(where + "unknown source_type '" + r["source_type"].get<std::string>() + "'");
  }
  if (r.contains("url") && !is_https(r["url"])) out.push_back(where + "url must be https://");
  if (!r.contains("effective_tax_year") || !r["effective_tax_year"].is_number_integer()) {
    out.push_back(where + "missing required integer 'effective_tax_year'");
  }
  if (r.contains("retrieved") && !is_iso_date(r["retrieved"])) out.push_back(where + "retrieved must be YYYY-MM-DD");
  if (r.contains("published") && !is_iso_date(r["published"])) out.push_back(where + "published must be YYYY-MM-DD");
  if (r.contains("content_sha256") && !is_hex64(r["content_sha256"])) {
    out.push_back(where + "content_sha256 must be 64 lowercase hex digits");
  }
  if (r.contains("archive_url") && !is_https(r["archive_url"])) out.push_back(where + "archive_url must be https://");
  if (r.contains("status")) {
    const auto& s = r["status"];
    if (!s.is_string() || (s != "current" && s != "superseded" && s != "stale")) {
      out.push_back(where + "status must be current, superseded or stale");
    }
  }
}

void validate_rule(const json& rule, std::size_t index, const json& refs,
                   std::set<std::string>& seen, std::vector<std::string>& out) {
  std::string where = "rule #" + std::to_string(index) + ": ";
  if (!rule.is_object()) {
    out.push_back(where + "must be an object");
    return;
  }
  if (!nonempty_string(rule, "rule_id")) {
    out.push_back(where + "missing rule_id");
  } else {
    const auto id = rule["rule_id"].get<std::string>();
    where = "rule '" + id + "': ";
    if (!seen.insert(id).second) out.push_back(where + "duplicate rule_id");
  }
  if (!rule.contains("refs") || !rule["refs"].is_array() || rule["refs"].empty()) {
    out.push_back(where + "has no reference (refs must list at least one ref_id)");
  } else {
    for (const auto& r : rule["refs"]) {
      if (!r.is_string() || r.get<std::string>().empty()) {
        out.push_back(where + "refs entries must be non-empty strings");
      } else if (!refs.is_object() || !refs.contains(r.get<std::string>())) {
        out.push_back(where + "cites unknown reference '" + r.get<std::string>() + "'");
      }
    }
  }
  if (!nonempty_string(rule, "unit") || !one_of(rule["unit"].get<std::string>(), kUnits)) {
    out.push_back(where + "unit missing or not recognized");
  }
  if (!nonempty_string(rule, "kind") || !one_of(rule["kind"].get<std::string>(), kKinds)) {
    out.push_back(where + "kind must be published, statutory or projected");
  } else if (rule["kind"] == "projected" && !nonempty_string(rule, "method")) {
    out.push_back(where + "projected values must state their method");
  }
  if (!rule.contains("effective_year") || !rule["effective_year"].is_number_integer()) {
    out.push_back(where + "missing integer effective_year");
  }
  if (!rule.contains("value")) {
    out.push_back(where + "missing value");
  } else if (nonempty_string(rule, "unit")) {
    const auto unit = rule["unit"].get<std::string>();
    const auto& v = rule["value"];
    if (unit == "table") {
      if (!v.is_array() && !v.is_object()) out.push_back(where + "table value must be an array or object");
    } else if (unit == "enum") {
      if (!v.is_string()) out.push_back(where + "enum value must be a string");
    } else if (!parses_as_decimal(v)) {
      out.push_back(where + "value must be a decimal string");
    } else if (unit == "usd") {
      const auto s = v.get<std::string>();
      const auto dot = s.find('.');
      if (dot != std::string::npos && s.size() - dot - 1 > 2) out.push_back(where + "usd value has more than 2 decimals");
    }
  }
}

}  // namespace

std::vector<std::string> validate_rules_json(const json& doc) {
  std::vector<std::string> out;
  if (!doc.is_object()) return {"document must be a JSON object"};
  if (!doc.contains("schema_version") || doc["schema_version"] != 1) out.push_back("schema_version must be 1");
  if (!nonempty_string(doc, "jurisdiction")) out.push_back("missing jurisdiction");
  if (!doc.contains("tax_year") || !doc["tax_year"].is_number_integer()) out.push_back("missing integer tax_year");
  if (!nonempty_string(doc, "status") || !one_of(doc["status"].get<std::string>(), kStatuses)) {
    out.push_back("status must be published, partial or pending");
  }
  const bool pending = doc.contains("status") && doc["status"] == "pending";
  if ((pending || (doc.contains("status") && doc["status"] == "partial")) && !nonempty_string(doc, "status_note")) {
    out.push_back("pending or partial rule files must explain themselves in status_note");
  }
  if (doc.contains("fallback_tax_year") && !doc["fallback_tax_year"].is_number_integer()) {
    out.push_back("fallback_tax_year must be an integer");
  }
  const json empty_obj = json::object();
  const json& refs = doc.contains("references") ? doc["references"] : empty_obj;
  if (!refs.is_object()) {
    out.push_back("references must be an object keyed by ref_id");
  } else {
    for (const auto& [key, r] : refs.items()) validate_reference(key, r, out);
  }
  if (!doc.contains("rules") || !doc["rules"].is_array()) {
    out.push_back("rules must be an array");
  } else {
    if (!pending && doc["rules"].empty()) out.push_back("a non-pending rule file must contain rules");
    std::set<std::string> seen;
    std::size_t i = 0;
    for (const auto& rule : doc["rules"]) validate_rule(rule, i++, refs, seen, out);
  }
  return out;
}

RuleSet RuleSet::from_json(const json& doc, std::string origin) {
  auto problems = validate_rules_json(doc);
  if (!problems.empty()) {
    std::ostringstream msg;
    msg << origin << ": " << problems.size() << " rule validation problem(s):";
    for (const auto& p : problems) msg << "\n  - " << p;
    throw RulesError(msg.str(), std::move(problems));
  }
  RuleSet rs;
  rs.origin_ = std::move(origin);
  rs.jurisdiction_ = doc["jurisdiction"].get<std::string>();
  rs.tax_year_ = doc["tax_year"].get<int>();
  rs.status_ = doc["status"].get<std::string>();
  if (doc.contains("fallback_tax_year")) rs.fallback_year_ = doc["fallback_tax_year"].get<int>();
  if (doc.contains("references")) {
    for (const auto& [key, r] : doc["references"].items()) {
      Reference ref;
      ref.ref_id = key;
      ref.source_type = r["source_type"].get<std::string>();
      ref.title = r["title"].get<std::string>();
      ref.document_id = r["document_id"].get<std::string>();
      ref.publisher = r["publisher"].get<std::string>();
      ref.url = r["url"].get<std::string>();
      ref.effective_tax_year = r["effective_tax_year"].get<int>();
      ref.retrieved = r["retrieved"].get<std::string>();
      ref.locator = r["locator"].get<std::string>();
      ref.published = r.value("published", "");
      ref.content_sha256 = r.value("content_sha256", "");
      ref.archive_url = r.value("archive_url", "");
      ref.status = r.value("status", "current");
      rs.references_.emplace(key, std::move(ref));
    }
  }
  for (const auto& j : doc["rules"]) {
    Rule rule;
    rule.rule_id = j["rule_id"].get<std::string>();
    rule.value = j["value"];
    rule.unit = j["unit"].get<std::string>();
    rule.effective_year = j["effective_year"].get<int>();
    rule.kind = j["kind"].get<std::string>();
    rule.refs = j["refs"].get<std::vector<std::string>>();
    rule.locator = j.value("locator", "");
    rule.note = j.value("note", "");
    rs.rules_.emplace(rule.rule_id, std::move(rule));
  }
  return rs;
}

RuleSet RuleSet::load_file(const std::filesystem::path& path) {
  std::ifstream in(path);
  if (!in) throw RulesError("cannot open rules file: " + path.string());
  json doc;
  try {
    doc = json::parse(in);
  } catch (const json::parse_error& e) {
    throw RulesError(path.string() + ": JSON parse error: " + e.what());
  }
  return from_json(doc, path.string());
}

RuleSet RuleSet::load_for_year(const std::filesystem::path& rules_dir, const std::string& jurisdiction,
                               int year) {
  const auto path = rules_dir / jurisdiction / (std::to_string(year) + ".json");
  RuleSet rs = load_file(path);
  if (rs.status_ != "pending") return rs;
  if (!rs.fallback_year_) {
    throw RulesError(path.string() + ": rules are pending and no fallback_tax_year is declared");
  }
  std::ifstream in(path);
  const json doc = json::parse(in);
  RuleSet fb = load_file(rules_dir / jurisdiction / (std::to_string(*rs.fallback_year_) + ".json"));
  fb.stale_ = true;
  fb.stale_reason_ = jurisdiction + " " + std::to_string(year) + " rules are pending (" +
                     doc.value("status_note", "") + "); using " + std::to_string(*rs.fallback_year_) +
                     " values";
  return fb;
}

bool RuleSet::has(const std::string& rule_id) const { return rules_.count(rule_id) != 0; }

const Rule& RuleSet::get(const std::string& rule_id) const {
  const auto it = rules_.find(rule_id);
  if (it == rules_.end()) {
    throw RulesError(origin_ + ": no rule '" + rule_id + "' for " + jurisdiction_ + " " +
                     std::to_string(tax_year_));
  }
  uses_.push_back(RuleUse{rule_id, it->second.refs});
  return it->second;
}

Money RuleSet::money(const std::string& rule_id) const {
  const Rule& r = get(rule_id);
  if (r.unit != "usd") throw RulesError("rule '" + rule_id + "' is not a usd value");
  return Money::parse(r.value.get<std::string>());
}

Decimal RuleSet::decimal(const std::string& rule_id) const {
  const Rule& r = get(rule_id);
  if (!r.value.is_string()) throw RulesError("rule '" + rule_id + "' is not a scalar");
  return Decimal::parse(r.value.get<std::string>());
}

std::int64_t RuleSet::integer(const std::string& rule_id) const {
  const Decimal d = decimal(rule_id);
  if (d.scale() != 0) throw RulesError("rule '" + rule_id + "' is not an integer");
  return d.units();
}

const nlohmann::json& RuleSet::table(const std::string& rule_id) const {
  const Rule& r = get(rule_id);
  if (r.unit != "table") throw RulesError("rule '" + rule_id + "' is not a table");
  return r.value;
}

const Reference& RuleSet::reference(const std::string& ref_id) const {
  const auto it = references_.find(ref_id);
  if (it == references_.end()) throw RulesError("unknown reference '" + ref_id + "'");
  return it->second;
}

}  // namespace tierline
