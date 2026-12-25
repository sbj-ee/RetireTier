#include "retiretier/citations.hpp"
#include "retiretier/heir_estate.hpp"
#include "retiretier/state_tax.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace retiretier {

namespace {

std::string to_lower_ascii(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  return out;
}

bool contains_ci(std::string_view haystack, std::string_view needle_lower) {
  if (needle_lower.empty()) return true;
  const std::string h = to_lower_ascii(haystack);
  return h.find(needle_lower) != std::string::npos;
}

bool starts_with(std::string_view s, std::string_view prefix) {
  return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

std::string format_usd(Money m) {
  const Money rounded = m.round_to_dollar();
  std::int64_t dollars = rounded.cents() / 100;
  const bool neg = dollars < 0;
  if (neg) dollars = -dollars;
  std::string digits = std::to_string(dollars);
  std::string with_commas;
  with_commas.reserve(digits.size() + digits.size() / 3 + 2);
  for (std::size_t i = 0; i < digits.size(); ++i) {
    if (i > 0 && (digits.size() - i) % 3 == 0) with_commas.push_back(',');
    with_commas.push_back(digits[i]);
  }
  return (neg ? "-$" : "$") + with_commas;
}

struct SimpleDate {
  int year = 0;
  int month = 0;
  int day = 0;
  bool valid() const { return year >= 1900 && month >= 1 && month <= 12 && day >= 1 && day <= 31; }
};

SimpleDate parse_iso_date(const std::string& s) {
  SimpleDate d;
  if (s.size() < 10 || s[4] != '-' || s[7] != '-') return {};
  try {
    d.year = std::stoi(s.substr(0, 4));
    d.month = std::stoi(s.substr(5, 2));
    d.day = std::stoi(s.substr(8, 2));
  } catch (...) {
    return {};
  }
  return d.valid() ? d : SimpleDate{};
}

SimpleDate today_local_date() {
  const auto now = std::chrono::system_clock::now();
  const std::time_t t = std::chrono::system_clock::to_time_t(now);
  std::tm tm_buf{};
#if defined(_WIN32)
  localtime_s(&tm_buf, &t);
#else
  localtime_r(&t, &tm_buf);
#endif
  return SimpleDate{tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday};
}

std::string format_iso_date(const SimpleDate& d) {
  std::ostringstream oss;
  oss << std::setfill('0') << std::setw(4) << d.year << '-' << std::setw(2) << d.month << '-' << std::setw(2)
      << d.day;
  return oss.str();
}

int months_between(const SimpleDate& older, const SimpleDate& newer) {
  if (!older.valid() || !newer.valid()) return 0;
  int months = (newer.year - older.year) * 12 + (newer.month - older.month);
  if (newer.day < older.day) --months;
  return months;
}

std::string short_jurisdiction(const std::string& j) {
  if (j == "us-federal") return "US";
  if (starts_with(j, "us-") && j.size() == 5) {
    std::string code = j.substr(3);
    for (char& c : code) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return code;
  }
  return j;
}

// As a reader knows it: "Wisconsin", not "us-wi".
std::string jurisdiction_name(const std::string& j) {
  if (j == "us-federal") return "Federal";
  if (j == "us-wi") return "Wisconsin";
  if (j == "us-az") return "Arizona";
  if (j == "us-fl") return "Florida";
  if (j == "us-tn") return "Tennessee";
  if (j == "us-tx") return "Texas";
  return j;
}

std::string topic_for_rule_id(const std::string& rule_id) {
  if (starts_with(rule_id, "wi.")) return "Wisconsin State Tax";
  if (starts_with(rule_id, "az.")) return "Arizona State Tax";
  if (starts_with(rule_id, "tn.")) return "Tennessee State Tax";
  if (starts_with(rule_id, "fl.")) return "Florida State Tax";
  if (starts_with(rule_id, "tx.")) return "Texas State Tax";
  if (starts_with(rule_id, "irmaa.") || starts_with(rule_id, "medicare.")) return "Medicare & IRMAA";
  if (starts_with(rule_id, "fica.") || rule_id == "ss.max_taxable_earnings") return "Payroll (FICA)";
  if (starts_with(rule_id, "rmd.") || starts_with(rule_id, "qcd.")) return "RMDs & QCDs";
  if (starts_with(rule_id, "early_withdrawal.")) return "Early Withdrawals (Pre-59½)";
  if (starts_with(rule_id, "ss.")) return "Social Security";
  if (starts_with(rule_id, "aca.")) return "ACA Marketplace";
  if (starts_with(rule_id, "niit.")) return "Net Investment Income Tax";
  if (starts_with(rule_id, "fed.")) return "Federal Income Tax";
  return "General";
}

std::string topic_for_rule_ids(const std::vector<std::string>& rule_ids, const std::string& jurisdiction) {
  if (rule_ids.empty()) {
    if (jurisdiction == "us-wi") return "Wisconsin State Tax";
    if (jurisdiction == "us-az") return "Arizona State Tax";
    if (jurisdiction == "us-tn") return "Tennessee State Tax";
    if (jurisdiction == "us-fl") return "Florida State Tax";
    if (jurisdiction == "us-tx") return "Texas State Tax";
    return "General";
  }
  std::map<std::string, int> counts;
  for (const auto& id : rule_ids) ++counts[topic_for_rule_id(id)];
  std::string best = counts.begin()->first;
  int best_n = counts.begin()->second;
  for (const auto& [t, n] : counts) {
    if (n > best_n) {
      best = t;
      best_n = n;
    }
  }
  return best;
}

std::string warning_kind_name(RuleWarningKind k) {
  switch (k) {
    case RuleWarningKind::PlanStartsPastLatestRules:
      return "plan_starts_past_latest_rules";
    case RuleWarningKind::RulesOlderThanReferenceYear:
      return "rules_older_than_reference_year";
    case RuleWarningKind::PendingRuleYear:
      return "pending_rule_year";
    case RuleWarningKind::ProvisionalOrPartialRules:
      return "provisional_or_partial_rules";
    case RuleWarningKind::StaleVerificationDate:
      return "stale_verification_date";
    case RuleWarningKind::SupersededOrStaleReference:
      return "superseded_or_stale_reference";
  }
  return "unknown";
}

struct LoadedRuleFile {
  std::string jurisdiction;
  int tax_year = 0;
  std::string status;
  std::string status_note;
  nlohmann::json doc;
};

std::map<std::string, std::vector<LoadedRuleFile>> scan_rule_files(const std::filesystem::path& rules_dir) {
  std::map<std::string, std::vector<LoadedRuleFile>> by_jurisdiction;
  if (rules_dir.empty() || !std::filesystem::exists(rules_dir) || !std::filesystem::is_directory(rules_dir)) {
    return by_jurisdiction;
  }
  std::error_code ec;
  for (const auto& dir_entry : std::filesystem::directory_iterator(rules_dir, ec)) {
    if (!dir_entry.is_directory(ec)) continue;
    const std::string jur = dir_entry.path().filename().string();
    if (jur == "schema" || (!jur.empty() && jur[0] == '.')) continue;
    for (const auto& file_entry : std::filesystem::directory_iterator(dir_entry.path(), ec)) {
      if (!file_entry.is_regular_file(ec)) continue;
      if (file_entry.path().extension() != ".json") continue;
      const std::string stem = file_entry.path().stem().string();
      int year = 0;
      try {
        std::size_t pos = 0;
        year = std::stoi(stem, &pos);
        if (pos != stem.size() || year < 1900 || year > 2200) continue;
      } catch (...) {
        continue;
      }
      std::ifstream in(file_entry.path());
      if (!in) continue;
      nlohmann::json doc;
      try {
        in >> doc;
      } catch (...) {
        continue;
      }
      if (!doc.is_object()) continue;
      LoadedRuleFile lf;
      lf.jurisdiction = doc.value("jurisdiction", jur);
      lf.tax_year = doc.value("tax_year", year);
      lf.status = doc.value("status", std::string{});
      lf.status_note = doc.value("status_note", std::string{});
      lf.doc = std::move(doc);
      by_jurisdiction[lf.jurisdiction].push_back(std::move(lf));
    }
  }
  for (auto& [jur, list] : by_jurisdiction) {
    std::sort(list.begin(), list.end(),
              [](const LoadedRuleFile& a, const LoadedRuleFile& b) { return a.tax_year < b.tax_year; });
  }
  return by_jurisdiction;
}

RulePackInfo build_pack_info(const std::string& jurisdiction, const std::vector<LoadedRuleFile>& files) {
  RulePackInfo info;
  info.jurisdiction = jurisdiction;
  const LoadedRuleFile* latest_usable = nullptr;
  const LoadedRuleFile* latest_any = nullptr;

  for (const auto& lf : files) {
    info.all_years.push_back(lf.tax_year);
    latest_any = &lf;
    if (lf.status == "published") {
      info.published_years.push_back(lf.tax_year);
      latest_usable = &lf;
    } else if (lf.status == "pending") {
      info.pending_years.push_back(lf.tax_year);
    } else {
      info.partial_years.push_back(lf.tax_year);
      if (!latest_usable) latest_usable = &lf;
    }

    if (lf.doc.contains("references") && lf.doc["references"].is_object()) {
      for (const auto& [ref_id, ref_obj] : lf.doc["references"].items()) {
        if (!ref_obj.is_object()) continue;
        const std::string retrieved = ref_obj.value("retrieved", std::string{});
        if (!retrieved.empty() && retrieved > info.latest_retrieved_date) {
          info.latest_retrieved_date = retrieved;
        }
      }
    }
  }

  if (!info.published_years.empty()) {
    info.earliest_published_year = info.published_years.front();
    info.latest_published_year = info.published_years.back();
  } else if (latest_usable) {
    info.earliest_published_year = latest_usable->tax_year;
    info.latest_published_year = latest_usable->tax_year;
  }

  if (latest_usable) {
    info.latest_status = latest_usable->status;
    if (latest_usable->doc.contains("rules") && latest_usable->doc["rules"].is_array()) {
      info.rule_count = static_cast<int>(latest_usable->doc["rules"].size());
    }
    if (latest_usable->doc.contains("references") && latest_usable->doc["references"].is_object()) {
      info.reference_count = static_cast<int>(latest_usable->doc["references"].size());
      for (const auto& [ref_id, ref_obj] : latest_usable->doc["references"].items()) {
        if (!ref_obj.is_object()) continue;
        const std::string st = to_lower_ascii(ref_obj.value("status", std::string{}));
        if (st == "stale" || st == "superseded") info.has_stale_reference = true;
      }
    }
    if (!latest_usable->status_note.empty()) info.status_note = latest_usable->status_note;
  } else if (latest_any) {
    info.latest_status = latest_any->status;
    info.status_note = latest_any->status_note;
  }

  if (info.status_note.empty() && latest_any && !latest_any->status_note.empty()) {
    info.status_note = latest_any->status_note;
  }

  return info;
}

int parse_rule_year_from_note(int plan_year, const std::string& rules_label) {
  // Expected: "published" or "projected from YYYY"
  const std::string prefix = "projected from ";
  if (starts_with(rules_label, prefix)) {
    try {
      return std::stoi(rules_label.substr(prefix.size()));
    } catch (...) {
      return plan_year;
    }
  }
  return plan_year;
}

std::string describe_rules_label(const std::string& jur_label, int plan_year, const std::string& rules_label) {
  if (rules_label.empty()) return {};
  if (rules_label == "published") {
    return jur_label + " rules: " + std::to_string(plan_year) + " (published)";
  }
  return jur_label + " rules: " + rules_label + " (indexed for " + std::to_string(plan_year) + ")";
}

Money sum_people_money(const PlanYear& y, Money (*getter)(const PlanPersonYear&)) {
  Money total;
  for (const auto& p : y.people) total += getter(p);
  return total;
}

void append_unique_citations(std::vector<CitationEntry>& dest, const std::vector<CitationEntry>& src) {
  std::set<std::tuple<std::string, int, std::string>> seen;
  for (const auto& c : dest) seen.emplace(c.jurisdiction, c.tax_year, c.ref_id);
  for (const auto& c : src) {
    if (seen.emplace(c.jurisdiction, c.tax_year, c.ref_id).second) {
      dest.push_back(c);
    }
  }
}

}  // namespace

bool RuleFreshnessSummary::only_pending_years() const {
  return has_warnings() && std::all_of(warnings.begin(), warnings.end(), [](const RuleWarning& w) {
    return w.kind == RuleWarningKind::PendingRuleYear;
  });
}

std::string RuleFreshnessSummary::status_bar_text(const std::string& plan_state) const {
  if (packs.empty()) return "Rules: none loaded";
  std::vector<std::string> parts;
  for (const auto& p : packs) {
    if (!plan_state.empty() && p.jurisdiction != "us-federal" && p.jurisdiction != plan_state) {
      continue;
    }
    std::string range;
    if (!p.published_years.empty()) {
      if (p.earliest_published_year == p.latest_published_year) {
        range = std::to_string(p.latest_published_year);
      } else {
        range = std::to_string(p.earliest_published_year) + "–" + std::to_string(p.latest_published_year);
      }
    } else if (!p.all_years.empty()) {
      range = std::to_string(p.all_years.back()) + " (" + p.latest_status + ")";
    } else {
      range = "none";
    }
    parts.push_back(short_jurisdiction(p.jurisdiction) + " " + range);
  }
  if (parts.empty()) {
    for (const auto& p : packs) {
      parts.push_back(short_jurisdiction(p.jurisdiction) + " " + std::to_string(p.latest_published_year));
    }
  }
  std::string out = "Rules: ";
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (i > 0) out += " · ";
    out += parts[i];
  }
  if (has_warnings()) out += only_pending_years() ? " (newer year pending)" : " (stale)";
  return out;
}

nlohmann::json RuleFreshnessSummary::to_json() const {
  nlohmann::json j;
  j["reference_year"] = reference_year;
  j["reference_date"] = reference_date;
  j["stale"] = has_warnings();
  j["packs"] = nlohmann::json::array();
  for (const auto& p : packs) {
    j["packs"].push_back({
        {"jurisdiction", p.jurisdiction},
        {"published_years", p.published_years},
        {"partial_years", p.partial_years},
        {"pending_years", p.pending_years},
        {"latest_published_year", p.latest_published_year},
        {"latest_status", p.latest_status},
        {"latest_retrieved_date", p.latest_retrieved_date},
        {"rule_count", p.rule_count},
        {"reference_count", p.reference_count},
    });
  }
  j["warnings"] = nlohmann::json::array();
  for (const auto& w : warnings) {
    j["warnings"].push_back({
        {"kind", warning_kind_name(w.kind)},
        {"jurisdiction", w.jurisdiction},
        {"rule_year", w.rule_year},
        {"message", w.message},
    });
  }
  return j;
}

RuleFreshnessSummary assess_rule_freshness(const std::filesystem::path& rules_dir,
                                           const RuleFreshnessOptions& options) {
  RuleFreshnessSummary out;
  SimpleDate ref_date;
  if (!options.reference_date.empty()) {
    ref_date = parse_iso_date(options.reference_date);
  }
  if (!ref_date.valid()) {
    if (options.reference_year > 0) {
      ref_date = SimpleDate{options.reference_year, 6, 30};
    } else {
      ref_date = today_local_date();
    }
  }
  out.reference_year = options.reference_year > 0 ? options.reference_year : ref_date.year;
  out.reference_date = format_iso_date(ref_date);

  const auto by_jur = scan_rule_files(rules_dir);
  for (const auto& [jur, files] : by_jur) {
    out.packs.push_back(build_pack_info(jur, files));
  }

  const bool has_plan_context = options.plan_start_year.has_value();

  for (const auto& pack : out.packs) {
    const bool relevant =
        !has_plan_context || pack.jurisdiction == "us-federal" ||
        (!options.plan_state.empty() && pack.jurisdiction == options.plan_state);
    if (!relevant) continue;
    const std::string name = jurisdiction_name(pack.jurisdiction);

    // 1. Provisional / partial / non-published pack.
    if (pack.published_years.empty()) {
      out.warnings.push_back(RuleWarning{
          RuleWarningKind::ProvisionalOrPartialRules,
          pack.jurisdiction,
          pack.latest_published_year,
          name + " rules have no published tax year (latest status: " +
              (pack.latest_status.empty() ? "unknown" : pack.latest_status) + ").",
      });
    } else if (pack.latest_status == "provisional" || pack.latest_status == "draft" ||
               pack.latest_status == "estimated") {
      out.warnings.push_back(RuleWarning{
          RuleWarningKind::ProvisionalOrPartialRules,
          pack.jurisdiction,
          pack.latest_published_year,
          name + " " + std::to_string(pack.latest_published_year) + " rules are marked " +
              pack.latest_status + " rather than final.",
      });
    }

    // 2. Plan starts past latest loaded rule year.
    if (options.plan_start_year && pack.latest_published_year > 0 &&
        *options.plan_start_year > pack.latest_published_year) {
      out.warnings.push_back(RuleWarning{
          RuleWarningKind::PlanStartsPastLatestRules,
          pack.jurisdiction,
          pack.latest_published_year,
          "Plan starts in " + std::to_string(*options.plan_start_year) + ", past the latest " + name +
              " published rules (" + std::to_string(pack.latest_published_year) +
              "); every plan year is extrapolated.",
      });
    }

    // 3. Latest rule year older than reference calendar year.
    if (pack.latest_published_year > 0 && pack.latest_published_year < out.reference_year) {
      out.warnings.push_back(RuleWarning{
          RuleWarningKind::RulesOlderThanReferenceYear,
          pack.jurisdiction,
          pack.latest_published_year,
          name + " rules only cover through " + std::to_string(pack.latest_published_year) +
              ", which is older than " + std::to_string(out.reference_year) + ".",
      });
    }

    // 4. Pending rule year within reference year or plan range.
    for (int pending_yr : pack.pending_years) {
      const bool touches_ref = pending_yr <= out.reference_year;
      const bool touches_plan = options.plan_start_year && options.plan_end_year &&
                                pending_yr >= *options.plan_start_year && pending_yr <= *options.plan_end_year;
      if (touches_ref || touches_plan) {
        std::string msg = name + " figures for " + std::to_string(pending_yr) +
                          " aren't in RetireTier yet; plans use " +
                          std::to_string(pack.latest_published_year) + "'s until they are.";
        out.warnings.push_back(RuleWarning{
            RuleWarningKind::PendingRuleYear,
            pack.jurisdiction,
            pending_yr,
            std::move(msg),
        });
      }
    }

    // 5. Verification / retrieved date staleness.
    if (!pack.latest_retrieved_date.empty() && options.max_verification_age_months > 0) {
      const SimpleDate retrieved = parse_iso_date(pack.latest_retrieved_date);
      if (retrieved.valid()) {
        const int age_months = months_between(retrieved, ref_date);
        if (age_months > options.max_verification_age_months) {
          out.warnings.push_back(RuleWarning{
              RuleWarningKind::StaleVerificationDate,
              pack.jurisdiction,
              pack.latest_published_year,
              name + " rules were last verified on " + pack.latest_retrieved_date + " (" +
                  std::to_string(age_months) + " months before " + out.reference_date + ").",
          });
        }
      }
    }

    // 6. Reference explicitly marked stale or superseded.
    if (pack.has_stale_reference) {
      out.warnings.push_back(RuleWarning{
          RuleWarningKind::SupersededOrStaleReference,
          pack.jurisdiction,
          pack.latest_published_year,
          name + " " + std::to_string(pack.latest_published_year) +
              " contains one or more citations marked stale or superseded.",
      });
    }
  }

  return out;
}

// ---- CitationCatalog --------------------------------------------------------

CitationCatalog load_citation_catalog(const std::filesystem::path& rules_dir) {
  CitationCatalog catalog;
  const auto by_jur = scan_rule_files(rules_dir);

  for (const auto& [jur, files] : by_jur) {
    catalog.packs.push_back(build_pack_info(jur, files));
    for (const auto& lf : files) {
      if (!lf.doc.contains("references") || !lf.doc["references"].is_object()) continue;

      std::map<std::string, std::vector<std::string>> ref_to_rules;
      if (lf.doc.contains("rules") && lf.doc["rules"].is_array()) {
        for (const auto& rule_obj : lf.doc["rules"]) {
          if (!rule_obj.is_object()) continue;
          const std::string rid = rule_obj.value("rule_id", std::string{});
          if (rid.empty() || !rule_obj.contains("refs") || !rule_obj["refs"].is_array()) continue;
          for (const auto& r : rule_obj["refs"]) {
            if (r.is_string()) ref_to_rules[r.get<std::string>()].push_back(rid);
          }
        }
      }

      for (const auto& [ref_id, ref_obj] : lf.doc["references"].items()) {
        if (!ref_obj.is_object()) continue;
        CitationEntry e;
        e.jurisdiction = lf.jurisdiction;
        e.tax_year = lf.tax_year;
        e.ref_id = ref_obj.value("ref_id", ref_id);
        e.source_type = ref_obj.value("source_type", std::string{});
        e.title = ref_obj.value("title", std::string{});
        e.document_id = ref_obj.value("document_id", std::string{});
        e.publisher = ref_obj.value("publisher", std::string{});
        e.url = ref_obj.value("url", std::string{});
        e.locator = ref_obj.value("locator", std::string{});
        e.published = ref_obj.value("published", std::string{});
        e.retrieved = ref_obj.value("retrieved", std::string{});
        e.status = ref_obj.value("status", std::string{});
        auto it = ref_to_rules.find(e.ref_id);
        if (it != ref_to_rules.end()) {
          e.rule_ids = it->second;
          std::sort(e.rule_ids.begin(), e.rule_ids.end());
          e.rule_ids.erase(std::unique(e.rule_ids.begin(), e.rule_ids.end()), e.rule_ids.end());
        }
        e.topic = topic_for_rule_ids(e.rule_ids, e.jurisdiction);
        catalog.entries.push_back(std::move(e));
      }
    }
  }

  std::sort(catalog.entries.begin(), catalog.entries.end(), [](const CitationEntry& a, const CitationEntry& b) {
    if (a.jurisdiction != b.jurisdiction) return a.jurisdiction < b.jurisdiction;
    if (a.tax_year != b.tax_year) return a.tax_year > b.tax_year;
    if (a.topic != b.topic) return a.topic < b.topic;
    return a.ref_id < b.ref_id;
  });

  return catalog;
}

std::vector<std::string> CitationCatalog::jurisdictions() const {
  std::set<std::string> s;
  for (const auto& e : entries) s.insert(e.jurisdiction);
  return {s.begin(), s.end()};
}

std::vector<std::string> CitationCatalog::topics() const {
  std::set<std::string> s;
  for (const auto& e : entries) s.insert(e.topic);
  return {s.begin(), s.end()};
}

std::vector<const CitationEntry*> CitationCatalog::filter(const std::string& query, const std::string& jurisdiction,
                                                          const std::string& topic) const {
  const std::string q = to_lower_ascii(query);
  std::vector<const CitationEntry*> matches;
  for (const auto& e : entries) {
    if (!jurisdiction.empty() && e.jurisdiction != jurisdiction) continue;
    if (!topic.empty() && e.topic != topic) continue;
    if (!q.empty()) {
      bool hit = contains_ci(e.title, q) || contains_ci(e.document_id, q) || contains_ci(e.publisher, q) ||
                 contains_ci(e.ref_id, q) || contains_ci(e.locator, q) || contains_ci(e.topic, q) ||
                 contains_ci(std::to_string(e.tax_year), q);
      if (!hit) {
        for (const auto& rid : e.rule_ids) {
          if (contains_ci(rid, q)) {
            hit = true;
            break;
          }
        }
      }
      if (!hit) continue;
    }
    matches.push_back(&e);
  }
  return matches;
}

const CitationEntry* CitationCatalog::find(const std::string& jurisdiction, int tax_year,
                                           const std::string& ref_id) const {
  for (const auto& e : entries) {
    if (e.jurisdiction == jurisdiction && e.tax_year == tax_year && e.ref_id == ref_id) return &e;
  }
  return nullptr;
}

std::vector<CitationEntry> CitationCatalog::for_rule_prefixes(const std::string& jurisdiction, int tax_year,
                                                              const std::vector<std::string>& prefixes) const {
  // Find best matching tax year in jurisdiction: exact year if present, else
  // latest earlier year, else nearest available year.
  int target_year = 0;
  int fallback_year = 0;
  for (const auto& e : entries) {
    if (e.jurisdiction != jurisdiction) continue;
    if (e.tax_year == tax_year) {
      target_year = tax_year;
      break;
    }
    if (e.tax_year < tax_year && e.tax_year > target_year) target_year = e.tax_year;
    if (e.tax_year > fallback_year) fallback_year = e.tax_year;
  }
  if (target_year == 0) target_year = fallback_year;
  if (target_year == 0) return {};

  std::vector<CitationEntry> out;
  for (const auto& e : entries) {
    if (e.jurisdiction != jurisdiction || e.tax_year != target_year) continue;
    bool matched = false;
    for (const auto& rid : e.rule_ids) {
      for (const auto& pfx : prefixes) {
        if (starts_with(rid, pfx)) {
          matched = true;
          break;
        }
      }
      if (matched) break;
    }
    if (matched) out.push_back(e);
  }
  return out;
}

// ---- MetricKey mapping & Explanations ---------------------------------------

std::optional<MetricKey> metric_key_from_column_header(const std::string& header) {
  if (header == "Federal") return MetricKey::FederalTax;
  if (header == "State") return MetricKey::StateTax;
  if (header == "Payroll") return MetricKey::PayrollTax;
  if (header == "Early Penalty") return MetricKey::EarlyWithdrawalPenalty;
  if (header == "IRMAA") return MetricKey::Irmaa;
  if (header == "Total tax") return MetricKey::TotalTax;
  if (header == "AGI") return MetricKey::Agi;
  if (header == "RMDs") return MetricKey::Rmd;
  if (header == "QCDs") return MetricKey::Qcd;
  if (header == "Withdrawn") return MetricKey::Withdrawal;
  if (header == "Converted") return MetricKey::Conversion;
  if (header == "Social Security") return MetricKey::SocialSecurity;
  if (header == "Premium credit") return MetricKey::PremiumCredit;
  if (header == "Health") return MetricKey::HealthPremiums;
  if (header == "Spending") return MetricKey::Spending;
  if (header == "Cash end") return MetricKey::CashEnd;
  if (header == "Unfunded") return MetricKey::Unfunded;
  if (header == "Dividends") return MetricKey::Dividends;
  if (header == "Sold") return MetricKey::BrokerageSale;
  if (header == "Gain/loss") return MetricKey::RealizedGain;
  if (header == "Brokerage end") return MetricKey::BrokerageEnd;
  if (header == "Trad. end" || header == "Traditional end") return MetricKey::TraditionalEnd;
  if (header == "Roth end") return MetricKey::RothEnd;
  if (header == "After tax") return MetricKey::AfterTaxValue;
  return std::nullopt;
}

CalculationExplanation explain_year_metric(const Plan& plan, const PlanResult& result, std::size_t year_index,
                                           MetricKey metric, const CitationCatalog& catalog) {
  if (year_index >= result.years.size()) {
    throw std::out_of_range("year_index out of range in explain_year_metric");
  }
  const PlanYear& y = result.years[year_index];
  const int fed_rule_year = parse_rule_year_from_note(y.year, y.federal_rules);
  const int state_rule_year = parse_rule_year_from_note(y.year, y.state_rules);
  const std::string fed_note = describe_rules_label("Federal", y.year, y.federal_rules);
  const std::string state_note =
      y.state_rules.empty() ? std::string{} : describe_rules_label("State", y.year, y.state_rules);
  const std::string state_jur = (plan.state && !plan.state->empty()) ? *plan.state : std::string("us-wi");

  CalculationExplanation ex;
  ex.metric = metric;
  ex.year = y.year;
  ex.rule_year_note = fed_note;

  switch (metric) {
    case MetricKey::FederalTax: {
      ex.title = "Federal Income Tax & NIIT — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.federal.total_federal_tax());
      ex.formula_summary =
          "Regular federal income tax (ordinary brackets plus stacked 0%/15%/20% preferential capital gains & "
          "qualified dividends) plus the 3.8% Net Investment Income Tax (NIIT) when MAGI exceeds the threshold.";
      ex.steps.push_back({"Adjusted Gross Income (AGI)", format_usd(y.federal.agi),
                          "Filing status: " + std::string(status_key(y.filing.status))});
      ex.steps.push_back({y.federal.itemized ? "Itemized deduction (Schedule A)" : "Standard deduction",
                          format_usd(y.federal.deduction),
                          y.federal.itemized ? "Exceeded standard deduction" : "Form 1040 line 12e"});
      if (y.federal.charitable_deduction > Money{}) {
        ex.steps.push_back({"Non-itemizer charitable deduction", format_usd(y.federal.charitable_deduction),
                            "Form 1040 line 12f (IRC 170(p))"});
      }
      if (y.federal.senior_deduction > Money{}) {
        ex.steps.push_back({"Senior bonus deduction", format_usd(y.federal.senior_deduction),
                            std::to_string(y.federal.senior_qualified_individuals) + " qualifying individual(s)"});
      }
      ex.steps.push_back({"Taxable income", format_usd(y.federal.taxable_income),
                          "Ordinary: " + format_usd(y.federal.ordinary_taxable_income) +
                              ", preferential: " + format_usd(y.federal.preferential_income)});
      ex.steps.push_back({"Federal regular income tax", format_usd(y.federal.federal_income_tax), "Form 1040 line 16"});
      ex.steps.push_back({"Net Investment Income Tax (3.8%)", format_usd(y.federal.niit),
                          "Net investment income: " + format_usd(y.federal.net_investment_income)});
      ex.steps.push_back({"Total federal tax", format_usd(y.federal.total_federal_tax()),
                          "Regular income tax + NIIT"});
      std::vector<std::string> pfxs = {"fed.brackets", "fed.standard_deduction", "fed.capital_gains", "niit."};
      if (y.federal.senior_deduction > Money{}) pfxs.push_back("fed.senior_deduction");
      if (y.federal.itemized) {
        pfxs.push_back("fed.salt");
        pfxs.push_back("fed.medical");
        pfxs.push_back("fed.charitable");
      }
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, pfxs);
      break;
    }

    case MetricKey::StateTax: {
      ex.title = "State Income Tax — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.state ? y.state->tax : Money{});
      ex.rule_year_note = state_note.empty() ? "No state income tax configured" : state_note;
      if (!y.state) {
        ex.formula_summary = "No state tax rules are configured for this plan.";
        ex.steps.push_back({"State income tax", "$0", "Plan has no state set"});
      } else if (state_jur == "us-tn" || state_jur == "us-fl" || state_jur == "us-tx") {
        const std::string name(state_display_name(state_jur));
        ex.formula_summary = name + " imposes no individual income tax (0% rate on earned income, retirement "
                                    "distributions, Social Security, and capital gains).";
        ex.steps.push_back({"Federal AGI", format_usd(y.state->federal_agi), ""});
        ex.steps.push_back({name + " income tax", "$0", "0% statutory/constitutional rate"});
        ex.citations = catalog.for_rule_prefixes(
            state_jur, state_rule_year, {std::string(state_primary_rule_prefix(state_jur))});
      } else if (state_jur == "us-az") {
        const auto& st = *y.state;
        ex.formula_summary =
            "Arizona Form 140 income tax: starts from federal AGI, adds non-Arizona municipal interest, subtracts "
            "Social Security benefits and U.S. government interest, subtracts the Arizona standard deduction and "
            "age-65+ exemptions ($2,100 per person), and applies the flat 2.5% tax rate.";
        ex.steps.push_back({"Federal AGI", format_usd(st.federal_agi), "Starting point for Arizona Form 140"});
        if (st.addition_state_municipal_interest > Money{}) {
          ex.steps.push_back({"Non-Arizona municipal interest",
                              "+" + format_usd(st.addition_state_municipal_interest), "A.R.S. § 43-1021(3)"});
        }
        if (st.subtraction_social_security > Money{}) {
          ex.steps.push_back({"Social Security subtraction", "-" + format_usd(st.subtraction_social_security),
                              "A.R.S. § 43-1022(10)"});
        }
        if (st.subtraction_us_government_interest > Money{}) {
          ex.steps.push_back({"U.S. government interest subtraction",
                              "-" + format_usd(st.subtraction_us_government_interest), "A.R.S. § 43-1022(4)"});
        }
        ex.steps.push_back({"Arizona income", format_usd(st.wisconsin_income), "After additions & subtractions"});
        ex.steps.push_back({"Arizona standard deduction", "-" + format_usd(st.standard_deduction),
                            "Conforms to federal basic standard deduction"});
        if (st.exemptions > Money{}) {
          ex.steps.push_back({"Age 65+ exemption", "-" + format_usd(st.exemptions), "A.R.S. § 43-1023(E)"});
        }
        ex.steps.push_back({"Arizona taxable income", format_usd(st.taxable_income), ""});
        ex.steps.push_back({"Arizona tax (2.5% flat)", format_usd(st.tax), "A.R.S. § 43-1011"});
        std::vector<std::string> pfxs = {"az.income_tax.rate", "az.standard_deduction"};
        if (st.subtraction_social_security > Money{}) pfxs.push_back("az.social_security");
        if (st.subtraction_us_government_interest > Money{}) pfxs.push_back("az.us_government_interest");
        if (st.addition_state_municipal_interest > Money{}) pfxs.push_back("az.municipal_interest");
        if (st.exemptions > Money{}) pfxs.push_back("az.exemption.age_65");
        ex.citations = catalog.for_rule_prefixes(state_jur, state_rule_year, pfxs);
      } else {
        const auto& st = *y.state;
        ex.formula_summary =
            "Wisconsin Form 1 income tax: starts from federal AGI, applies state additions/subtractions (such as "
            "exempting Social Security and U.S. government interest), sliding-scale standard deduction, personal "
            "exemptions, bracket tax, and nonrefundable/refundable credits.";
        ex.steps.push_back({"Federal AGI", format_usd(st.federal_agi), "Starting point for Wisconsin Form 1"});
        if (st.subtraction_social_security > Money{}) {
          ex.steps.push_back(
              {"Social Security subtraction", "-" + format_usd(st.subtraction_social_security), "Schedule SB line 4"});
        }
        if (st.subtraction_us_government_interest > Money{}) {
          ex.steps.push_back({"U.S. government interest subtraction",
                              "-" + format_usd(st.subtraction_us_government_interest), "Schedule SB line 2"});
        }
        if (st.subtraction_retirement > Money{}) {
          ex.steps.push_back({"Age 67+ retirement subtraction", "-" + format_usd(st.subtraction_retirement),
                              "Schedule SB line 16"});
        }
        ex.steps.push_back({"Wisconsin income", format_usd(st.wisconsin_income), "After additions & subtractions"});
        ex.steps.push_back({"Wisconsin standard deduction", "-" + format_usd(st.standard_deduction), "Sliding scale"});
        ex.steps.push_back({"Personal exemptions", "-" + format_usd(st.exemptions), "Per person + age 65+ bonus"});
        ex.steps.push_back({"Wisconsin taxable income", format_usd(st.taxable_income), ""});
        ex.steps.push_back({"Tax before credits", format_usd(st.tax_before_credits), "Form 1 line 12"});
        if (st.credits > Money{}) {
          ex.steps.push_back({"Nonrefundable credits", "-" + format_usd(st.credits),
                              "Itemized, school property tax, and married-couple credits"});
        }
        if (st.homestead_credit > Money{}) {
          ex.steps.push_back({"Homestead credit (refundable)", "-" + format_usd(st.homestead_credit), "Schedule H"});
        }
        ex.steps.push_back({"Net Wisconsin tax", format_usd(st.tax), ""});
        std::vector<std::string> pfxs = {"wi.brackets", "wi.standard_deduction", "wi.exemption"};
        if (st.married_couple_credit > Money{}) pfxs.push_back("wi.married_couple_credit");
        if (st.school_property_tax_credit > Money{}) pfxs.push_back("wi.school_property_tax_credit");
        if (st.homestead_credit > Money{}) pfxs.push_back("wi.homestead_credit");
        if (st.subtraction_retirement > Money{}) pfxs.push_back("wi.retirement_subtraction");
        ex.citations = catalog.for_rule_prefixes(state_jur, state_rule_year, pfxs);
      }
      break;
    }

    case MetricKey::PayrollTax: {
      ex.title = "Employee Payroll Tax (FICA) — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.payroll_tax);
      ex.formula_summary =
          "Employee FICA taxes on working-year wages: Social Security (OASDI 6.2% up to the annual taxable wage base "
          "per worker), Medicare (1.45% on all wages), and Additional Medicare Tax (0.9% above the filing-status "
          "threshold).";
      ex.steps.push_back({"Household wages", format_usd(y.household.income.wages), "Working-year covered wages"});
      ex.steps.push_back({"Social Security (OASDI)", format_usd(y.payroll.oasdi), "6.2% up to per-worker wage cap"});
      ex.steps.push_back({"Medicare (HI)", format_usd(y.payroll.medicare), "1.45% on all wages"});
      ex.steps.push_back({"Additional Medicare Tax", format_usd(y.payroll.additional_medicare),
                          "0.9% on household wages above threshold"});
      ex.steps.push_back({"Total employee payroll tax", format_usd(y.payroll_tax), ""});
      ex.citations =
          catalog.for_rule_prefixes("us-federal", fed_rule_year, {"fica.", "ss.max_taxable_earnings"});
      break;
    }

    case MetricKey::EarlyWithdrawalPenalty: {
      ex.title = "Early-Withdrawal Penalty (IRC 72(t)) — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.early_withdrawal_penalty);
      ex.formula_summary =
          "10% additional tax on pre-59½ distributions from traditional retirement accounts and non-qualified Roth "
          "earnings, after Rule of 55 (employer plan after separation at 55+), 72(t) SEPP, and Roth contribution-basis "
          "exceptions.";
      for (const auto& py : y.people) {
        if (!py.alive) continue;
        if (py.rule_of_55_exempt > Money{}) {
          ex.steps.push_back({py.name + ": Rule of 55 exempt", format_usd(py.rule_of_55_exempt),
                              "Employer plan separated at age 55+ (IRC 72(t)(2)(A)(v))"});
        }
        if (py.sepp_exempt > Money{}) {
          ex.steps.push_back({py.name + ": 72(t) SEPP exempt", format_usd(py.sepp_exempt),
                              "Substantially Equal Periodic Payments (IRC 72(t)(2)(A)(iv))"});
        }
        if (py.roth_basis_withdrawn > Money{}) {
          ex.steps.push_back({py.name + ": Roth basis withdrawn", format_usd(py.roth_basis_withdrawn),
                              "Tax- and penalty-free under IRC 408A(d)(4)"});
        }
        if (py.roth_earnings_withdrawn > Money{}) {
          ex.steps.push_back({py.name + ": Roth earnings withdrawn early", format_usd(py.roth_earnings_withdrawn),
                              "Taxed as ordinary income + 10% penalty"});
        }
        if (py.early_withdrawal_penalty > Money{}) {
          ex.steps.push_back({py.name + ": 10% early-withdrawal penalty", format_usd(py.early_withdrawal_penalty),
                              "IRC 72(t)(1)"});
        }
      }
      ex.steps.push_back({"Total early-withdrawal penalty", format_usd(y.early_withdrawal_penalty), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"early_withdrawal."});
      break;
    }

    case MetricKey::Irmaa: {
      ex.title = "Medicare IRMAA Surcharges — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.irmaa_surcharge);
      ex.formula_summary =
          "Income-Related Monthly Adjustment Amount (IRMAA) surcharges on Medicare Part B and Part D, determined from "
          "MAGI (AGI + tax-exempt interest) two tax years earlier (or this year's MAGI when Form SSA-44 applies).";
      ex.steps.push_back({"This year's IRMAA MAGI", format_usd(y.federal.irmaa_magi),
                          "AGI + tax-exempt interest (used for future lookback)"});
      if (y.ssa44_override) {
        ex.steps.push_back({"Form SSA-44 override", "Active", "Uses this year's MAGI instead of 2-year lookback"});
      }
      for (std::size_t i = 0; i < y.people.size(); ++i) {
        const auto& p = y.people[i];
        const std::string name = i < plan.people.size() && !plan.people[i].name.empty()
                                     ? plan.people[i].name
                                     : ("Person " + std::to_string(i + 1));
        if (p.irmaa.status == IrmaaStatus::NotOnMedicare) {
          ex.steps.push_back({name, "$0", "Not on Medicare this year"});
        } else if (p.irmaa.status == IrmaaStatus::MissingMagi) {
          ex.steps.push_back({name, "Unknown", "Missing lookback MAGI record"});
        } else {
          const auto& iy = p.irmaa.year();
          const Money person_total =
              iy.annual_addon + iy.part_d_monthly_addon * static_cast<std::int64_t>(iy.months_on_medicare);
          ex.steps.push_back({name + " (Tier " + std::to_string(iy.tier) + ")", format_usd(person_total),
                              "Lookback tax year " + std::to_string(iy.lookback_tax_year) + ", " +
                                  std::to_string(iy.months_on_medicare) + " mo on Medicare"});
        }
      }
      ex.steps.push_back({"Total IRMAA surcharge (Part B + Part D)", format_usd(y.irmaa_surcharge),
                          "Part D share: " + format_usd(y.irmaa_part_d)});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"irmaa.", "medicare."});
      break;
    }

    case MetricKey::TotalTax: {
      ex.title = "Total Annual Tax — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.total_tax);
      if (!state_note.empty()) ex.rule_year_note = fed_note + " · " + state_note;
      ex.formula_summary =
          "Sum of federal income tax + NIIT, state income tax, Medicare IRMAA surcharges (Parts B & D), and employee "
          "FICA payroll taxes for the year.";
      ex.steps.push_back({"Federal income tax + NIIT", format_usd(y.federal.total_federal_tax()), ""});
      ex.steps.push_back({"State income tax", format_usd(y.state ? y.state->tax : Money{}), ""});
      ex.steps.push_back({"Medicare IRMAA surcharges", format_usd(y.irmaa_surcharge), ""});
      ex.steps.push_back({"Employee payroll tax (FICA)", format_usd(y.payroll_tax), ""});
      if (y.early_withdrawal_penalty > Money{}) {
        ex.steps.push_back({"Early-withdrawal penalty (10%)", format_usd(y.early_withdrawal_penalty), "IRC 72(t)"});
      }
      ex.steps.push_back({"Total tax", format_usd(y.total_tax), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year,
                                               {"fed.brackets", "fed.standard_deduction", "niit.", "irmaa."});
      if (y.state) {
        append_unique_citations(ex.citations,
                                catalog.for_rule_prefixes(state_jur, state_rule_year, {std::string(state_primary_rule_prefix(state_jur))}));
      }
      if (y.payroll_tax > Money{}) {
        append_unique_citations(ex.citations, catalog.for_rule_prefixes("us-federal", fed_rule_year, {"fica."}));
      }
      if (y.early_withdrawal_penalty > Money{}) {
        append_unique_citations(ex.citations, catalog.for_rule_prefixes("us-federal", fed_rule_year, {"early_withdrawal."}));
      }
      break;
    }

    case MetricKey::Agi: {
      ex.title = "Federal Adjusted Gross Income (AGI) — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.federal.agi);
      ex.formula_summary =
          "Total taxable income (wages, interest, dividends, net capital gains/losses, pensions, taxable IRA "
          "distributions excluding QCDs, Roth conversions, and taxable Social Security) minus Schedule 1 adjustments.";
      ex.steps.push_back({"Income before Social Security", format_usd(y.federal.income_before_social_security),
                          "Wages, interest, dividends, capital gains, pensions, IRA - QCD, conversions"});
      ex.steps.push_back({"Taxable Social Security", format_usd(y.federal.taxable_social_security),
                          "Provisional income: " + format_usd(y.federal.provisional_income)});
      if (y.household.income.adjustments > Money{}) {
        ex.steps.push_back({"Adjustments to income", "-" + format_usd(y.household.income.adjustments), "Schedule 1"});
      }
      ex.steps.push_back({"Federal AGI", format_usd(y.federal.agi), "Form 1040 line 11"});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year,
                                               {"fed.brackets", "ss.base_amount", "fed.capital_loss_limit"});
      break;
    }

    case MetricKey::Rmd: {
      const Money total_rmd = sum_people_money(y, [](const PlanPersonYear& p) { return p.rmd; });
      ex.title = "Required Minimum Distributions (RMDs) — " + std::to_string(y.year);
      ex.formatted_value = format_usd(total_rmd);
      ex.formula_summary =
          "Prior year-end traditional retirement balance divided by the IRS Uniform Lifetime Table distribution "
          "period for each person who has reached their SECURE 2.0 RMD applicable age (73 or 75).";
      for (std::size_t i = 0; i < y.people.size(); ++i) {
        const auto& p = y.people[i];
        const std::string name = i < plan.people.size() && !plan.people[i].name.empty()
                                     ? plan.people[i].name
                                     : ("Person " + std::to_string(i + 1));
        ex.steps.push_back({name + " RMD", format_usd(p.rmd),
                            "Start traditional balance: " + format_usd(p.traditional_start)});
      }
      ex.steps.push_back({"Total household RMDs", format_usd(total_rmd), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"rmd."});
      break;
    }

    case MetricKey::Qcd: {
      const Money total_qcd = sum_people_money(y, [](const PlanPersonYear& p) { return p.qcd; });
      ex.title = "Qualified Charitable Distributions (QCDs) — " + std::to_string(y.year);
      ex.formatted_value = format_usd(total_qcd);
      ex.formula_summary =
          "Direct transfers from a traditional IRA to qualified charities (age 70.5+, up to the annual indexed limit) "
          "that satisfy RMD obligations without being included in federal AGI.";
      ex.steps.push_back({"Household QCDs", format_usd(total_qcd), "Excluded from taxable IRA distributions"});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"qcd."});
      break;
    }

    case MetricKey::Withdrawal: {
      const Money total_w = sum_people_money(y, [](const PlanPersonYear& p) { return p.withdrawal; });
      const Money total_rmd = sum_people_money(y, [](const PlanPersonYear& p) { return p.rmd; });
      const Money total_qcd = sum_people_money(y, [](const PlanPersonYear& p) { return p.qcd; });
      const Money total_sp = sum_people_money(y, [](const PlanPersonYear& p) { return p.spending_withdrawal; });
      ex.title = "Traditional Withdrawals — " + std::to_string(y.year);
      ex.formatted_value = format_usd(total_w);
      ex.formula_summary =
          "Total gross distributions from traditional IRA/401(k) accounts, including RMDs, QCDs, planned withdrawals, "
          "and any additional top-up withdrawals required to fund spending and taxes.";
      ex.steps.push_back({"Required minimum distributions (RMDs)", format_usd(total_rmd), ""});
      ex.steps.push_back({"Qualified charitable distributions (QCDs)", format_usd(total_qcd), "Not taxed"});
      ex.steps.push_back({"Spending/tax top-up withdrawals", format_usd(total_sp), ""});
      ex.steps.push_back({"Total gross traditional withdrawals", format_usd(total_w), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"rmd.", "qcd."});
      break;
    }

    case MetricKey::Conversion: {
      const Money total_conv = sum_people_money(y, [](const PlanPersonYear& p) { return p.conversion; });
      ex.title = "Roth Conversions — " + std::to_string(y.year);
      ex.formatted_value = format_usd(total_conv);
      ex.formula_summary =
          "Amount converted from traditional retirement accounts to Roth accounts according to the plan's conversion "
          "strategy, taxed as ordinary income in the year of conversion.";
      ex.steps.push_back({"Total Roth conversion", format_usd(total_conv),
                          y.conversion_stopped_by.empty() ? "" : ("Limited by: " + y.conversion_stopped_by)});
      ex.steps.push_back({"Resulting ordinary taxable income", format_usd(y.federal.ordinary_taxable_income), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"fed.brackets", "irmaa."});
      break;
    }

    case MetricKey::SocialSecurity: {
      const Money total_ss = sum_people_money(y, [](const PlanPersonYear& p) { return p.social_security; });
      ex.title = "Social Security Benefits — " + std::to_string(y.year);
      ex.formatted_value = format_usd(total_ss);
      ex.formula_summary =
          "Gross Social Security benefits received during the year and the federally taxable share (0%, up to 50%, or "
          "up to 85%) determined by IRS Pub. 915 provisional income thresholds.";
      ex.steps.push_back({"Gross Social Security benefits", format_usd(total_ss), ""});
      ex.steps.push_back({"Provisional income", format_usd(y.federal.provisional_income),
                          "Other income + tax-exempt interest + 50% of SS"});
      ex.steps.push_back({"Federally taxable Social Security", format_usd(y.federal.taxable_social_security),
                          "Included in federal AGI"});
      if (y.state && y.state->subtraction_social_security > Money{}) {
        const std::string sname(state_display_name(state_jur));
        ex.steps.push_back({sname + " exemption", "-" + format_usd(y.state->subtraction_social_security),
                            sname + " fully exempts Social Security"});
      }
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year,
                                               {"ss.base_amount", "ss.adjusted_base_amount", "ss.inclusion_rate",
                                                "ss.full_retirement_age"});
      break;
    }

    case MetricKey::PremiumCredit: {
      const Money ptc = y.premium_tax_credit ? y.premium_tax_credit->credit : Money{};
      ex.title = "ACA Premium Tax Credit — " + std::to_string(y.year);
      ex.formatted_value = format_usd(ptc);
      ex.formula_summary =
          "Form 8962 Marketplace Premium Tax Credit based on household income as a percentage of the Federal Poverty "
          "Line (FPL) and the benchmark second-lowest-cost silver plan premium.";
      if (y.premium_tax_credit) {
        const auto& c = *y.premium_tax_credit;
        ex.steps.push_back({"Household income", format_usd(c.household_income),
                            std::to_string(c.income_percent) + "% of FPL (" + format_usd(c.poverty_line) + ")"});
        ex.steps.push_back({"Annual expected contribution", format_usd(c.annual_contribution), ""});
        ex.steps.push_back({"Enrollment premiums", format_usd(c.enrollment_premiums),
                            std::to_string(c.coverage_months) + " coverage month(s)"});
        ex.steps.push_back({"Premium tax credit", format_usd(c.credit), "Form 8962 line 24"});
      } else {
        ex.steps.push_back({"Premium tax credit", "$0", "No Marketplace coverage this year"});
      }
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"aca."});
      break;
    }

    case MetricKey::HealthPremiums: {
      ex.title = "Net Marketplace Health Premiums — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.health_premiums);
      ex.formula_summary = "Marketplace enrollment premiums minus the Form 8962 Premium Tax Credit.";
      if (y.premium_tax_credit) {
        ex.steps.push_back({"Gross enrollment premiums", format_usd(y.premium_tax_credit->enrollment_premiums), ""});
        ex.steps.push_back({"Less Premium Tax Credit", "-" + format_usd(y.premium_tax_credit->credit), ""});
      }
      ex.steps.push_back({"Net Marketplace premiums", format_usd(y.health_premiums), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"aca."});
      break;
    }

    case MetricKey::Spending: {
      ex.title = "Annual Spending — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.spending);
      ex.formula_summary =
          "Planned household living expenses for the year (after inflation growth and any survivor spending adjustment).";
      ex.steps.push_back({"Living spending", format_usd(y.spending), ""});
      ex.steps.push_back({"Total taxes paid", format_usd(y.total_tax), ""});
      if (y.health_premiums > Money{}) {
        ex.steps.push_back({"Net Marketplace premiums", format_usd(y.health_premiums), ""});
      }
      ex.steps.push_back({"Unfunded shortfall", format_usd(y.unfunded), ""});
      break;
    }

    case MetricKey::CashEnd: {
      ex.title = "Ending Cash Balance — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.cash_end);
      ex.formula_summary =
          "Starting cash balance plus interest and net inflows minus outflows used to fund spending and taxes (excluding "
          "any ring-fenced cash buckets).";
      ex.steps.push_back({"Starting cash", format_usd(y.cash_start), ""});
      ex.steps.push_back({"Cash interest", format_usd(y.cash_interest), ""});
      ex.steps.push_back({"Ending cash", format_usd(y.cash_end), ""});
      break;
    }

    case MetricKey::Unfunded: {
      ex.title = "Unfunded Shortfall — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.unfunded);
      ex.formula_summary = "Spending, health premiums, and taxes that available liquid accounts could not cover.";
      ex.steps.push_back({"Spending", format_usd(y.spending), ""});
      ex.steps.push_back({"Total tax", format_usd(y.total_tax), ""});
      ex.steps.push_back({"Unfunded shortfall", format_usd(y.unfunded), ""});
      break;
    }

    case MetricKey::Dividends: {
      ex.title = "Brokerage Dividends — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.dividends);
      ex.formula_summary = "Dividends generated by taxable brokerage holdings during the year.";
      ex.steps.push_back({"Brokerage starting balance", format_usd(y.brokerage_start), ""});
      ex.steps.push_back({"Dividends", format_usd(y.dividends), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"fed.capital_gains", "niit."});
      break;
    }

    case MetricKey::BrokerageSale: {
      ex.title = "Brokerage Sales — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.brokerage_sale);
      ex.formula_summary = "Gross proceeds from taxable brokerage sales needed to fund spending and taxes.";
      ex.steps.push_back({"Gross brokerage sale", format_usd(y.brokerage_sale), ""});
      ex.steps.push_back({"Realized long-term gain/loss", format_usd(y.realized_gain), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", fed_rule_year, {"fed.capital_gains", "niit."});
      break;
    }

    case MetricKey::RealizedGain: {
      ex.title = "Realized Capital Gain / Loss — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.realized_gain);
      ex.formula_summary =
          "Realized long-term capital gain or loss from brokerage sales (sale proceeds minus proportional cost basis).";
      ex.steps.push_back({"Brokerage sale proceeds", format_usd(y.brokerage_sale), ""});
      ex.steps.push_back({"Realized gain/loss", format_usd(y.realized_gain), ""});
      ex.steps.push_back({"Taxed at 0% / 15% / 20%",
                          format_usd(y.federal.taxed_at_0) + " / " + format_usd(y.federal.taxed_at_15) + " / " +
                              format_usd(y.federal.taxed_at_20),
                          "Preferential capital gains worksheet"});
      ex.citations =
          catalog.for_rule_prefixes("us-federal", fed_rule_year, {"fed.capital_gains", "fed.capital_loss_limit", "fed.home_sale.exclusion"});
      break;
    }

    case MetricKey::BrokerageEnd: {
      ex.title = "Ending Brokerage Balance — " + std::to_string(y.year);
      ex.formatted_value = format_usd(y.brokerage_end);
      ex.formula_summary = "Taxable brokerage account value at year end after sales, dividends, and market return.";
      ex.steps.push_back({"Starting brokerage", format_usd(y.brokerage_start), ""});
      ex.steps.push_back({"Sales", "-" + format_usd(y.brokerage_sale), ""});
      ex.steps.push_back({"Ending brokerage", format_usd(y.brokerage_end),
                          "Ending cost basis: " + format_usd(y.brokerage_basis_end)});
      break;
    }

    case MetricKey::TraditionalEnd: {
      const Money start_t = sum_people_money(y, [](const PlanPersonYear& p) { return p.traditional_start; });
      const Money w_t = sum_people_money(y, [](const PlanPersonYear& p) { return p.withdrawal; });
      const Money c_t = sum_people_money(y, [](const PlanPersonYear& p) { return p.conversion; });
      const Money end_t = sum_people_money(y, [](const PlanPersonYear& p) { return p.traditional_end; });
      ex.title = "Ending Traditional Balance — " + std::to_string(y.year);
      ex.formatted_value = format_usd(end_t);
      ex.formula_summary =
          "Year-end pre-tax traditional IRA/401(k) balance: (start - withdrawals - conversions + contributions) grown "
          "at the year's investment return.";
      ex.steps.push_back({"Starting traditional balance", format_usd(start_t), ""});
      ex.steps.push_back({"Withdrawals", "-" + format_usd(w_t), ""});
      ex.steps.push_back({"Roth conversions", "-" + format_usd(c_t), ""});
      ex.steps.push_back({"Ending traditional balance", format_usd(end_t), ""});
      break;
    }

    case MetricKey::RothEnd: {
      const Money start_r = sum_people_money(y, [](const PlanPersonYear& p) { return p.roth_start; });
      const Money c_r = sum_people_money(y, [](const PlanPersonYear& p) { return p.conversion; });
      const Money w_r = sum_people_money(y, [](const PlanPersonYear& p) { return p.roth_withdrawal; });
      const Money end_r = sum_people_money(y, [](const PlanPersonYear& p) { return p.roth_end; });
      ex.title = "Ending Roth Balance — " + std::to_string(y.year);
      ex.formatted_value = format_usd(end_r);
      ex.formula_summary =
          "Year-end tax-free Roth balance: (start + conversions + contributions - Roth withdrawals) grown at the "
          "year's investment return.";
      ex.steps.push_back({"Starting Roth balance", format_usd(start_r), ""});
      ex.steps.push_back({"Roth conversions added", format_usd(c_r), ""});
      if (w_r > Money{}) ex.steps.push_back({"Roth withdrawals", "-" + format_usd(w_r), ""});
      ex.steps.push_back({"Ending Roth balance", format_usd(end_r), ""});
      break;
    }

    case MetricKey::AfterTaxValue: {
      const auto atv = after_tax_value(plan, y);
      const Money val = atv.value_or(Money{});
      const Money end_t = sum_people_money(y, [](const PlanPersonYear& p) { return p.traditional_end; });
      const Money end_r = sum_people_money(y, [](const PlanPersonYear& p) { return p.roth_end; });
      ex.title = "After-Tax Ending Wealth — " + std::to_string(y.year);
      ex.formatted_value = format_usd(val);
      ex.formula_summary =
          "Cash + Roth + traditional balance discounted by ending_traditional_tax_rate + brokerage minus unrealized "
          "gains taxed at ending_capital_gains_tax_rate.";
      ex.steps.push_back({"Ending cash", format_usd(y.cash_end), "100% after-tax"});
      ex.steps.push_back({"Ending Roth", format_usd(end_r), "100% after-tax"});
      ex.steps.push_back({"Ending traditional (gross)", format_usd(end_t), "Discounted at ending traditional tax rate"});
      ex.steps.push_back({"Ending brokerage (gross)", format_usd(y.brokerage_end),
                          "Cost basis: " + format_usd(y.brokerage_basis_end)});
      ex.steps.push_back({"After-tax value", format_usd(val), ""});
      break;
    }

    case MetricKey::SummaryEndingValue:
    case MetricKey::SummaryLifetimeTax:
    case MetricKey::SummarySpending:
    case MetricKey::SummaryEndingBalances:
    case MetricKey::SummaryHeirEstate:
      return explain_summary_metric(plan, result, metric, catalog);
  }

  return ex;
}

CalculationExplanation explain_summary_metric(const Plan& plan, const PlanResult& result, MetricKey metric,
                                              const CitationCatalog& catalog) {
  CalculationExplanation ex;
  ex.metric = metric;
  ex.year = 0;

  const int ref_rule_year =
      result.years.empty() ? plan.start_year : parse_rule_year_from_note(result.years.front().year, result.years.front().federal_rules);
  const std::string state_jur = (plan.state && !plan.state->empty()) ? *plan.state : std::string("us-wi");
  ex.rule_year_note = result.any_projected_rules
                          ? ("Rules span " + std::to_string(plan.start_year) + "–" +
                             std::to_string(plan.end_year) + " (later years indexed from latest published rules)")
                          : ("Published rules used for all plan years (" + std::to_string(plan.start_year) +
                             "–" + std::to_string(plan.end_year) + ")");

  const Money total_bal =
      result.ending_traditional + result.ending_roth + result.ending_cash + result.ending_brokerage;

  switch (metric) {
    case MetricKey::SummaryEndingValue: {
      const Money hero = result.ending_after_tax.value_or(total_bal);
      ex.title = result.ending_after_tax ? "Ending After-Tax Wealth (Summary)" : "Ending Total Balances (Summary)";
      ex.formatted_value = format_usd(hero);
      ex.formula_summary = result.ending_after_tax
                               ? "Final-year cash + Roth + traditional balance discounted by ending_traditional_tax_rate "
                                 "+ brokerage minus unrealized gains taxed at ending_capital_gains_tax_rate."
                               : "Sum of final-year traditional, Roth, cash, and brokerage balances.";
      ex.steps.push_back({"Ending traditional", format_usd(result.ending_traditional), ""});
      ex.steps.push_back({"Ending Roth", format_usd(result.ending_roth), ""});
      ex.steps.push_back({"Ending cash", format_usd(result.ending_cash), ""});
      ex.steps.push_back({"Ending brokerage", format_usd(result.ending_brokerage),
                          "Cost basis: " + format_usd(result.ending_brokerage_basis)});
      ex.steps.push_back({result.ending_after_tax ? "After-tax ending value" : "Total ending balances",
                          format_usd(hero), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", ref_rule_year, {"fed.brackets", "fed.capital_gains"});
      break;
    }

    case MetricKey::SummaryLifetimeTax: {
      ex.title = "Lifetime Tax Breakdown (" + std::to_string(plan.start_year) + "–" +
                 std::to_string(plan.end_year) + ")";
      ex.formatted_value = format_usd(result.total);
      ex.formula_summary =
          "Cumulative federal income tax + NIIT, state income tax, Medicare IRMAA surcharges, and employee FICA "
          "payroll taxes across every year of the plan.";
      ex.steps.push_back({"Federal income tax + NIIT", format_usd(result.total_federal), ""});
      ex.steps.push_back({"State income tax", format_usd(result.total_state), ""});
      ex.steps.push_back({"Medicare IRMAA surcharges", format_usd(result.total_irmaa), ""});
      ex.steps.push_back({"Employee payroll tax (FICA)", format_usd(result.total_payroll), ""});
      if (result.total_early_withdrawal_penalty > Money{}) {
        ex.steps.push_back({"Early-withdrawal penalty (10%)", format_usd(result.total_early_withdrawal_penalty), "IRC 72(t)"});
      }
      ex.steps.push_back({"Total lifetime tax", format_usd(result.total), ""});
      ex.citations = catalog.for_rule_prefixes("us-federal", ref_rule_year,
                                               {"fed.brackets", "fed.standard_deduction", "niit.", "irmaa."});
      if (plan.state && !plan.state->empty()) {
        append_unique_citations(ex.citations, catalog.for_rule_prefixes(state_jur, ref_rule_year, {"wi.brackets"}));
      }
      if (result.total_payroll > Money{}) {
        append_unique_citations(ex.citations, catalog.for_rule_prefixes("us-federal", ref_rule_year, {"fica."}));
      }
      if (result.total_early_withdrawal_penalty > Money{}) {
        append_unique_citations(ex.citations, catalog.for_rule_prefixes("us-federal", ref_rule_year, {"early_withdrawal."}));
      }
      break;
    }

    case MetricKey::SummarySpending: {
      Money total_spending;
      for (const auto& y : result.years) total_spending += y.spending;
      ex.title = "Lifetime Spending & Funding (" + std::to_string(plan.start_year) + "–" +
                 std::to_string(plan.end_year) + ")";
      ex.formatted_value = format_usd(total_spending);
      ex.formula_summary =
          "Total planned living spending funded across the plan horizon, plus any unfunded shortfall where liquid "
          "accounts ran out.";
      ex.steps.push_back({"Total planned spending", format_usd(total_spending), ""});
      ex.steps.push_back({"Net Marketplace health premiums", format_usd(result.total_health_premiums),
                          "After " + format_usd(result.total_premium_tax_credit) + " in credits"});
      ex.steps.push_back({"Total unfunded shortfall", format_usd(result.total_unfunded),
                          result.total_unfunded == Money{} ? "Fully funded" : "Shortfall occurred"});
      if (result.total_premium_tax_credit > Money{}) {
        ex.citations = catalog.for_rule_prefixes("us-federal", ref_rule_year, {"aca."});
      }
      break;
    }

    case MetricKey::SummaryEndingBalances: {
      ex.title = "Ending Account Balances (" + std::to_string(plan.end_year) + ")";
      ex.formatted_value = format_usd(total_bal);
      ex.formula_summary = "Final-year gross balances across all modeled account types.";
      ex.steps.push_back({"Traditional IRA / 401(k)", format_usd(result.ending_traditional), "Pre-tax"});
      ex.steps.push_back({"Roth IRA / 401(k)", format_usd(result.ending_roth), "Tax-free"});
      ex.steps.push_back({"Cash", format_usd(result.ending_cash), ""});
      ex.steps.push_back({"Taxable brokerage", format_usd(result.ending_brokerage),
                          "Cost basis: " + format_usd(result.ending_brokerage_basis)});
      ex.steps.push_back({"Total gross ending balances", format_usd(total_bal), ""});
      break;
    }

    case MetricKey::SummaryHeirEstate: {
      const HeirEstateSummary h = heir_estate(plan, result);
      ex.title = "After-Tax Estate to Heirs (Summary)";
      ex.formatted_value = format_usd(h.net_after_tax_estate);
      ex.formula_summary =
          "Gross ending balances (traditional + Roth + brokerage + cash) minus the heirs' income tax on the "
          "traditional balance, taken as that balance times the heir's marginal tax rate" +
          std::string(h.heir_rate_is_default ? " (24% default: heir_marginal_rate not set)" : "") +
          ". Under the SECURE Act / SECURE 2.0 10-year rule, heirs who are not eligible designated beneficiaries "
          "must empty an inherited traditional account by the end of the 10th year after the death; it is valued "
          "here as one liquidation at that rate, without growth or spreading over the 10 years. Qualified inherited "
          "Roth distributions are tax-free, and taxable brokerage gets a step-up in basis at death.";
      ex.steps.push_back({"Ending traditional", format_usd(h.traditional), "Pre-tax"});
      if (h.ird_deduction > Money{}) {
        ex.steps.push_back({"Estate tax on the traditional balance", format_usd(h.ird_deduction),
                            "IRC 691(c): the estate tax less the tax figured without the traditional balance; heirs "
                            "deduct it (an itemized deduction, IRC 67(b)(7)) from the income they take out"});
      }
      ex.steps.push_back({"Heir tax on traditional at " + h.heir_marginal_rate.to_string(),
                          format_usd(h.traditional_heir_tax),
                          h.ird_deduction > Money{}
                              ? "(Traditional - estate tax on it) x heir marginal rate, rounded to the cent"
                              : "Traditional x heir marginal rate, rounded to the cent"});
      ex.steps.push_back({"Traditional after heir tax", format_usd(h.traditional_after_tax), ""});
      ex.steps.push_back({"Ending Roth", format_usd(h.roth), "Tax-free to heirs (IRC 408A(d))"});
      ex.steps.push_back({"Ending brokerage", format_usd(h.brokerage),
                          "Step-up in basis (IRC 1014(a)) removes " + format_usd(h.brokerage_gain_stepped_up) +
                              " of unrealized gain; cost basis " + format_usd(h.brokerage_basis)});
      ex.steps.push_back({"Ending cash", format_usd(h.cash), "Tax-free to heirs"});
      ex.steps.push_back({"Gross ending balances", format_usd(h.gross_ending), ""});
      if (h.estate_tax > Money{}) {
        ex.steps.push_back({"Federal estate tax, the accounts' share", format_usd(h.estate_tax),
                            "Estate tax of " + format_usd(result.ending_estate_tax) + " on the whole estate of " +
                                format_usd(result.ending_estate) +
                                " (IRC 2001, 2010), in proportion to the accounts' part of it"});
      }
      if (h.charity > Money{}) {
        ex.steps.push_back({"Charitable bequests, the accounts' share", format_usd(h.charity),
                            "Bequests of " + format_usd(result.ending_estate_charity) +
                                " (IRC 2055), in proportion to the accounts' part of the estate"});
      }
      ex.steps.push_back({"After-tax estate to heirs", format_usd(h.net_after_tax_estate),
                          "Gross ending balances minus heir tax on traditional, estate tax and charity"});
      if (h.mortgage > Money{}) {
        ex.steps.push_back({"Mortgage still owed at the end", format_usd(h.mortgage),
                            "For information only; not subtracted, because the home's value is not modeled"});
      }
      ex.citations = catalog.for_rule_prefixes(
          "us-federal", ref_rule_year,
          h.estate_tax > Money{} ? std::vector<std::string>{"fed.inherited_", "fed.estate."}
                                 : std::vector<std::string>{"fed.inherited_"});
      break;
    }

    default:
      if (!result.years.empty()) {
        return explain_year_metric(plan, result, 0, metric, catalog);
      }
      break;
  }

  return ex;
}

}  // namespace retiretier
