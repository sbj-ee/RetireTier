#include "retiretier/rules.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <set>
#include <sstream>

#include "retiretier/date.hpp"

namespace retiretier {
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

bool is_money_string(const json& v) {
  if (!parses_as_decimal(v)) return false;
  const auto s = v.get<std::string>();
  const auto dot = s.find('.');
  return dot == std::string::npos || s.size() - dot - 1 <= 2;
}

bool is_nonnegative_money_string(const json& v) {
  return is_money_string(v) && v.get<std::string>().front() != '-';
}

Money money_of(const json& v) { return Money::parse(v.get<std::string>()); }

// Rate schedule: [{"over": usd, "rate": 0..1}, ...], starting at 0, ascending.
void validate_brackets(const json& v, const std::string& where, std::vector<std::string>& out) {
  if (!v.is_array() || v.empty()) {
    out.push_back(where + "bracket table must be a non-empty array");
    return;
  }
  const Decimal one = Decimal::from_int(1);
  std::optional<Money> prev;
  for (std::size_t i = 0; i < v.size(); ++i) {
    const auto& row = v[i];
    const std::string at = where + "bracket row " + std::to_string(i) + ": ";
    if (!row.is_object() || !row.contains("over") || !is_nonnegative_money_string(row["over"])) {
      out.push_back(at + "needs 'over' as a non-negative usd string");
      continue;
    }
    if (!row.contains("rate") || !parses_as_decimal(row["rate"])) {
      out.push_back(at + "needs 'rate' as a decimal string");
    } else {
      const Decimal r = Decimal::parse(row["rate"].get<std::string>());
      if (r < Decimal{} || one < r) out.push_back(at + "rate must be between 0 and 1");
    }
    const Money over = money_of(row["over"]);
    if (i == 0 && over != Money{}) out.push_back(at + "first bracket must start at 0");
    if (prev && over <= *prev) out.push_back(at + "brackets must be strictly ascending");
    prev = over;
  }
}

// IRMAA tiers: rows ascending by magi_max, the last (and only the last)
// open-ended with magi_max null.
void validate_irmaa_tiers(const json& v, const std::string& where, std::vector<std::string>& out) {
  if (!v.is_array() || v.empty()) {
    out.push_back(where + "IRMAA tier table must be a non-empty array");
    return;
  }
  std::optional<Money> prev;
  for (std::size_t i = 0; i < v.size(); ++i) {
    const auto& row = v[i];
    const std::string at = where + "tier row " + std::to_string(i) + ": ";
    const bool last = i + 1 == v.size();
    if (!row.is_object()) {
      out.push_back(at + "must be an object");
      continue;
    }
    if (!row.contains("tier") || !row["tier"].is_number_integer()) out.push_back(at + "needs integer 'tier'");
    if (!row.contains("monthly_addon") || !is_nonnegative_money_string(row["monthly_addon"])) {
      out.push_back(at + "needs 'monthly_addon' as a non-negative usd string");
    }
    if (!row.contains("magi_max")) {
      out.push_back(at + "needs 'magi_max' (usd string, or null for the top tier)");
    } else if (row["magi_max"].is_null()) {
      if (!last) out.push_back(at + "only the last tier may be open-ended");
    } else if (!is_nonnegative_money_string(row["magi_max"])) {
      out.push_back(at + "magi_max must be a usd string or null");
    } else {
      if (last) out.push_back(at + "the last tier must be open-ended (magi_max null)");
      if (!row.contains("max_inclusive") || !row["max_inclusive"].is_boolean()) {
        out.push_back(at + "needs boolean 'max_inclusive'");
      }
      const Money max = money_of(row["magi_max"]);
      if (prev && max <= *prev) out.push_back(at + "magi_max must be strictly ascending");
      prev = max;
    }
  }
}

// RMD applicable age: rows with optional born_before / born_on_or_after
// dates and either "reserved": true or a whole or half-year "age".
void validate_applicable_age(const json& v, const std::string& where, std::vector<std::string>& out) {
  if (!v.is_array() || v.empty()) {
    out.push_back(where + "applicable age table must be a non-empty array");
    return;
  }
  for (std::size_t i = 0; i < v.size(); ++i) {
    const auto& row = v[i];
    const std::string at = where + "row " + std::to_string(i) + ": ";
    if (!row.is_object()) {
      out.push_back(at + "must be an object");
      continue;
    }
    for (const char* k : {"born_before", "born_on_or_after"}) {
      if (row.contains(k) && !is_iso_date(row[k])) out.push_back(at + k + " must be YYYY-MM-DD");
    }
    if (row.contains("reserved") && !row["reserved"].is_boolean()) out.push_back(at + "reserved must be boolean");
    if (row.value("reserved", false)) continue;
    if (!row.contains("age") || !parses_as_decimal(row["age"])) {
      out.push_back(at + "needs 'age' as a decimal string (or reserved: true)");
      continue;
    }
    const Decimal age = Decimal::parse(row["age"].get<std::string>());
    if (age.units() <= 0 || (age.units() * 2) % age.denominator() != 0) {
      out.push_back(at + "age must be a positive whole or half year");
    }
  }
}

// Uniform Lifetime: {"max_age": int, "divisors": {"<age>": "<positive decimal>"}}.
void validate_uniform_lifetime(const json& v, const std::string& where, std::vector<std::string>& out) {
  if (!v.is_object() || !v.contains("divisors") || !v["divisors"].is_object()) {
    out.push_back(where + "needs a 'divisors' object");
    return;
  }
  if (!v.contains("max_age") || !v["max_age"].is_number_integer()) {
    out.push_back(where + "needs integer 'max_age'");
  } else if (!v["divisors"].contains(std::to_string(v["max_age"].get<int>()))) {
    out.push_back(where + "has no divisor for max_age");
  }
  for (const auto& [age, d] : v["divisors"].items()) {
    const bool age_ok = !age.empty() && age.size() <= 3 &&
                        std::all_of(age.begin(), age.end(), [](char c) { return c >= '0' && c <= '9'; });
    if (!age_ok) out.push_back(where + "divisor key '" + age + "' is not an age");
    if (!parses_as_decimal(d) || Decimal::parse(d.get<std::string>()) <= Decimal{}) {
      out.push_back(where + "divisor for age " + age + " must be a positive decimal string");
    }
  }
}

bool has_infix(const std::string& id, const std::string& infix) { return id.find(infix) != std::string::npos; }

// Checks the shape of tables the engine reads, so bad data fails at load
// time with a clear message instead of deep inside a calculation.
void validate_table(const std::string& id, const json& v, const std::string& where, std::vector<std::string>& out) {
  if (has_infix(id, ".brackets.")) {
    validate_brackets(v, where, out);
  } else if (id.rfind("irmaa.partb.tiers.", 0) == 0 || id.rfind("irmaa.partd.tiers.", 0) == 0) {
    validate_irmaa_tiers(v, where, out);
  } else if (id == "rmd.applicable_age") {
    validate_applicable_age(v, where, out);
  } else if (id == "rmd.uniform_lifetime") {
    validate_uniform_lifetime(v, where, out);
  }
}

constexpr std::array<const char*, 6> kIndexes = {"cpi_u", "chained_cpi_u", "part_b_premium", "awi", "part_d_premium",
                                                  "fixed"};
constexpr std::array<const char*, 3> kRoundings = {"down", "up", "nearest"};

// One index spec: {"index", "round", "to", ["fields"], ["rate"]}. Fields
// name the usd columns of a table to index; a scalar spec indexes the usd
// value. Index "fixed" is a growth rate set in the statute itself (such as
// "101 percent of the prior year's amount"), given as "rate"; the other
// indexes take theirs from the scenario's assumptions.
void validate_index_spec(const json& spec, const json& rule, const std::string& where, std::vector<std::string>& out) {
  if (!spec.is_object()) {
    out.push_back(where + "indexing must be \"none\", \"not_projected\", an index spec or an array of them");
    return;
  }
  for (const auto& [k, v] : spec.items()) {
    if (k != "index" && k != "round" && k != "to" && k != "fields" && k != "rate") {
      out.push_back(where + "indexing has unknown key '" + k + "'");
    }
  }
  if (!nonempty_string(spec, "index") || !one_of(spec["index"].get<std::string>(), kIndexes)) {
    out.push_back(where + "indexing index must be cpi_u, chained_cpi_u, part_b_premium, awi, part_d_premium or fixed");
  } else if (spec["index"] == "fixed") {
    if (!spec.contains("rate") || !parses_as_decimal(spec["rate"]) ||
        Decimal::parse(spec["rate"].get<std::string>()) < Decimal::parse("-0.5") ||
        Decimal::from_int(1) < Decimal::parse(spec["rate"].get<std::string>())) {
      out.push_back(where + "indexing \"fixed\" needs a 'rate' between -0.5 and 1 (a decimal string)");
    }
  } else if (spec.contains("rate")) {
    out.push_back(where + "indexing 'rate' is only for index \"fixed\" (" + spec["index"].get<std::string>() +
                  " takes the scenario's rate)");
  }
  if (!nonempty_string(spec, "round") || !one_of(spec["round"].get<std::string>(), kRoundings)) {
    out.push_back(where + "indexing round must be down, up or nearest");
  }
  if (!spec.contains("to") || !is_nonnegative_money_string(spec["to"]) || money_of(spec["to"]) <= Money{}) {
    out.push_back(where + "indexing 'to' must be a positive usd string");
  }
  const std::string unit = nonempty_string(rule, "unit") ? rule["unit"].get<std::string>() : "";
  if (unit == "table") {
    if (!spec.contains("fields") || !spec["fields"].is_array() || spec["fields"].empty()) {
      out.push_back(where + "indexing a table needs 'fields'");
      return;
    }
    if (!rule.contains("value")) return;
    const json& v = rule["value"];
    const json rows = v.is_array() ? v : json::array({v});
    for (const auto& f : spec["fields"]) {
      if (!f.is_string()) {
        out.push_back(where + "indexing fields must be strings");
        continue;
      }
      const auto name = f.get<std::string>();
      bool seen = false;
      for (const auto& row : rows) {
        if (!row.is_object() || !row.contains(name)) continue;
        seen = true;
        if (!row[name].is_null() && !is_money_string(row[name])) {
          out.push_back(where + "indexed field '" + name + "' must hold usd strings (or null)");
          break;
        }
      }
      if (!seen) out.push_back(where + "indexed field '" + name + "' does not appear in the table");
    }
  } else {
    if (spec.contains("fields")) out.push_back(where + "indexing 'fields' applies only to tables");
    if (unit != "usd") out.push_back(where + "only usd values and table fields can be indexed");
  }
}

void validate_indexing(const json& rule, const std::string& where, std::vector<std::string>& out) {
  if (!rule.contains("indexing")) {
    out.push_back(where + "missing indexing (none, not_projected, or an index spec)");
    return;
  }
  const json& ix = rule["indexing"];
  if (ix.is_string()) {
    if (ix != "none" && ix != "not_projected") out.push_back(where + "indexing must be \"none\" or \"not_projected\" when a string");
  } else if (ix.is_array()) {
    if (ix.empty()) out.push_back(where + "indexing array must not be empty");
    for (const auto& spec : ix) validate_index_spec(spec, rule, where, out);
  } else {
    validate_index_spec(ix, rule, where, out);
  }
  if (rule.contains("effective_through")) {
    const json& t = rule["effective_through"];
    if (!t.is_number_integer()) {
      out.push_back(where + "effective_through must be an integer year");
    } else if (rule.contains("effective_year") && rule["effective_year"].is_number_integer() &&
               t.get<int>() < rule["effective_year"].get<int>()) {
      out.push_back(where + "effective_through is before effective_year");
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
  validate_indexing(rule, where, out);
  if (!rule.contains("value")) {
    out.push_back(where + "missing value");
  } else if (nonempty_string(rule, "unit")) {
    const auto unit = rule["unit"].get<std::string>();
    const auto& v = rule["value"];
    if (unit == "table") {
      if (!v.is_array() && !v.is_object()) {
        out.push_back(where + "table value must be an array or object");
      } else if (nonempty_string(rule, "rule_id")) {
        validate_table(rule["rule_id"].get<std::string>(), v, where, out);
      }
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
    if (doc.contains("tax_year") && doc["tax_year"].is_number_integer()) {
      const int year = doc["tax_year"].get<int>();
      for (const auto& rule : doc["rules"]) {
        if (rule.is_object() && rule.contains("effective_through") && rule["effective_through"].is_number_integer() &&
            rule["effective_through"].get<int>() < year) {
          out.push_back("rule '" + rule.value("rule_id", std::string("?")) + "': expired (effective_through " +
                        std::to_string(rule["effective_through"].get<int>()) + ") but listed for tax year " +
                        std::to_string(year));
        }
      }
    }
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
  rs.status_note_ = doc.value("status_note", "");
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
    rule.indexing = j["indexing"];
    if (j.contains("effective_through")) rule.effective_through = j["effective_through"].get<int>();
    rule.method = j.value("method", "");
    rule.refs = j["refs"].get<std::vector<std::string>>();
    rule.locator = j.value("locator", "");
    rule.note = j.value("note", "");
    prepare_rule(rule);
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

namespace {
void require_identity(const RuleSet& rs, const std::string& jurisdiction, int year) {
  if (rs.jurisdiction() != jurisdiction || rs.tax_year() != year) {
    throw RulesError(rs.origin() + ": file says " + rs.jurisdiction() + " " + std::to_string(rs.tax_year()) +
                     " but its path says " + jurisdiction + " " + std::to_string(year));
  }
}
}  // namespace

RuleSet RuleSet::load_for_year(const std::filesystem::path& rules_dir, const std::string& jurisdiction,
                               int year) {
  const auto file_for = [&](int y) { return rules_dir / jurisdiction / (std::to_string(y) + ".json"); };
  RuleSet rs = load_file(file_for(year));
  require_identity(rs, jurisdiction, year);
  if (rs.status_ != "pending") return rs;
  if (!rs.fallback_year_) {
    throw RulesError(rs.origin_ + ": rules are pending and no fallback_tax_year is declared");
  }
  const int fallback = *rs.fallback_year_;
  if (fallback >= year) {
    throw RulesError(rs.origin_ + ": fallback_tax_year " + std::to_string(fallback) +
                     " must be earlier than " + std::to_string(year));
  }
  RuleSet fb = load_file(file_for(fallback));
  require_identity(fb, jurisdiction, fallback);
  if (fb.status_ == "pending") {
    throw RulesError(rs.origin_ + ": fallback year " + std::to_string(fallback) + " is itself pending");
  }
  fb.stale_ = true;
  fb.stale_reason_ = jurisdiction + " " + std::to_string(year) + " rules are pending (" + rs.status_note_ +
                     "); using " + std::to_string(fallback) + " values";
  return fb;
}

bool RuleSet::has(const std::string& rule_id) const { return rules_.count(rule_id) != 0; }

const Rule* RuleSet::find(const std::string& rule_id) const {
  const auto it = rules_.find(rule_id);
  return it == rules_.end() ? nullptr : &it->second;
}

void Trace::record(RuleUse use) {
  if (!seen_.emplace(use.jurisdiction, use.rules_tax_year, use.rule_id).second) return;
  uses_.push_back(std::move(use));
}

bool Trace::any_stale() const {
  return std::any_of(uses_.begin(), uses_.end(), [](const RuleUse& u) { return u.stale; });
}

bool Trace::any_projected() const {
  return std::any_of(uses_.begin(), uses_.end(), [](const RuleUse& u) { return u.kind == "projected"; });
}

void Trace::clear() {
  uses_.clear();
  seen_.clear();
}

const Rule& Rules::get(const std::string& rule_id) const {
  const Rule* r = set_->find(rule_id);
  if (r == nullptr) {
    const auto om = set_->omitted().find(rule_id);
    if (om != set_->omitted().end()) {
      throw RulesError(set_->origin() + ": rule '" + rule_id + "' is not available for " + set_->jurisdiction() + " " +
                       std::to_string(set_->tax_year()) + ": " + om->second);
    }
    throw RulesError(set_->origin() + ": no rule '" + rule_id + "' for " + set_->jurisdiction() + " " +
                     std::to_string(set_->tax_year()));
  }
  if (trace_ != nullptr) {
    trace_->record(RuleUse{rule_id, r->refs, r->kind, r->method, r->effective_year, set_->jurisdiction(),
                           set_->tax_year(), set_->stale()});
  }
  return *r;
}

void prepare_rule(Rule& rule) {
  rule.parsed_decimal.reset();
  rule.parsed_money.reset();
  rule.parsed_schedule.reset();
  try {
    if (rule.value.is_string()) {
      const auto& text = rule.value.get_ref<const std::string&>();
      rule.parsed_decimal = Decimal::parse(text);
      if (rule.unit == "usd") rule.parsed_money = Money::parse(text);
    }
  } catch (const std::exception&) {
    // Left unparsed: a lookup parses `value` itself and reports the error.
  }
  if (rule.unit != "table" || !rule.value.is_array() || rule.value.empty()) return;
  try {
    Schedule s;
    for (const auto& row : rule.value) {
      if (!row.is_object() || !row.contains("over") || !row.contains("rate")) return;
      const Bracket b{Money::parse(row.at("over").get<std::string>()), Decimal::parse(row.at("rate").get<std::string>())};
      if (!s.empty() && b.start <= s.back().start) return;
      s.push_back(b);
    }
    if (s.front().start != Money{}) return;
    rule.parsed_schedule = std::move(s);
  } catch (const std::exception&) {
    // Not a rate schedule, or a bad one: schedule_from_rule reports it.
  }
}

Money Rules::money(const std::string& rule_id) const {
  const Rule& r = get(rule_id);
  if (r.unit != "usd") throw RulesError("rule '" + rule_id + "' is not a usd value");
  if (r.parsed_money) return *r.parsed_money;
  return Money::parse(r.value.get<std::string>());
}

Decimal Rules::decimal(const std::string& rule_id) const {
  const Rule& r = get(rule_id);
  if (!r.value.is_string()) throw RulesError("rule '" + rule_id + "' is not a scalar");
  if (r.parsed_decimal) return *r.parsed_decimal;
  return Decimal::parse(r.value.get<std::string>());
}

std::int64_t Rules::integer(const std::string& rule_id) const {
  const Decimal d = decimal(rule_id);
  if (d.scale() != 0) throw RulesError("rule '" + rule_id + "' is not an integer");
  return d.units();
}

const nlohmann::json& Rules::table(const std::string& rule_id) const {
  const Rule& r = get(rule_id);
  if (r.unit != "table") throw RulesError("rule '" + rule_id + "' is not a table");
  return r.value;
}

const Reference& RuleSet::reference(const std::string& ref_id) const {
  const auto it = references_.find(ref_id);
  if (it == references_.end()) throw RulesError("unknown reference '" + ref_id + "'");
  return it->second;
}

}  // namespace retiretier
