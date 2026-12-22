#include "retiretier/projection.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include "retiretier/int128.hpp"

namespace retiretier {
namespace {

using nlohmann::json;

// "0.025" -> "2.5%".
std::string percent(const Decimal& rate) {
  const int scale = rate.scale() >= 2 ? rate.scale() - 2 : 0;
  const std::int64_t units = rate.scale() >= 2 ? rate.units() : rate.units() * (rate.scale() == 1 ? 10 : 100);
  std::string s = Decimal::from_units(units, scale).to_string();
  if (s.find('.') != std::string::npos) {
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
  }
  return s + "%";
}

Rounding parse_rounding(const std::string& s) {
  if (s == "down") return Rounding::Down;
  if (s == "up") return Rounding::Up;
  if (s == "nearest") return Rounding::Nearest;
  throw RulesError("unknown rounding '" + s + "'");
}

void check_rate(const char* name, const Decimal& rate) {
  if (rate < Decimal::parse("-0.5") || Decimal::from_int(1) < rate) {
    throw std::invalid_argument(std::string("projection assumption ") + name + " must be between -50% and 100% a year");
  }
}

void require_identity(const RuleSet& rs, const std::string& jurisdiction, int year) {
  if (rs.jurisdiction() != jurisdiction || rs.tax_year() != year) {
    throw RulesError(rs.origin() + ": file says " + rs.jurisdiction() + " " + std::to_string(rs.tax_year()) +
                     " but its path says " + jurisdiction + " " + std::to_string(year));
  }
}

}  // namespace

const Decimal& ProjectionAssumptions::rate_for(const std::string& index) const {
  if (index == "cpi_u") return cpi_u;
  if (index == "chained_cpi_u") return chained_cpi_u;
  if (index == "part_b_premium") return part_b_premium;
  if (index == "awi") return awi;
  if (index == "part_d_premium") return part_d_premium;
  throw RulesError("unknown index '" + index + "'");
}

Decimal ProjectionAssumptions::rate_for(const std::string& index, int year) const {
  const Decimal& rate = rate_for(index);
  const auto it = inflation_by_year.find(year - 1);
  return it == inflation_by_year.end() ? rate : shifted_rate(rate, it->second, assumed_inflation);
}

bool ProjectionAssumptions::varies(int from, int to) const {
  const auto it = inflation_by_year.lower_bound(from);  // growth into from + 1 follows year from
  return it != inflation_by_year.end() && it->first < to;
}

std::string ProjectionAssumptions::describe() const {
  std::string d = "cpi_u " + percent(cpi_u) + ", chained_cpi_u " + percent(chained_cpi_u) + ", part_b_premium " +
                  percent(part_b_premium) + ", awi " + percent(awi) + ", part_d_premium " + percent(part_d_premium);
  if (!inflation_by_year.empty()) {
    d += ", shifted by inflation by year against " + percent(assumed_inflation) + " assumed";
  }
  return d;
}

Decimal shifted_rate(const Decimal& rate, const Decimal& actual, const Decimal& assumed) {
  using detail::i128;
  constexpr i128 kNano = 1'000'000'000;
  const auto nano = [](const Decimal& d) { return static_cast<i128>(d.units()) * (kNano / d.denominator()); };
  const i128 den = kNano + nano(assumed);
  if (den <= 0 || kNano + nano(actual) <= 0) throw std::invalid_argument("inflation must be above -1");
  const i128 grown = detail::round_div((kNano + nano(rate)) * (kNano + nano(actual)), den) - kNano;
  return Decimal::from_units(detail::to_i64(grown), Decimal::kMaxScale);
}

Money round_to_multiple(Money value, Money to, Rounding mode) {
  if (to <= Money{}) throw std::invalid_argument("rounding multiple must be positive");
  const detail::i128 v = value.cents();
  const detail::i128 t = to.cents();
  detail::i128 q = v / t;
  const detail::i128 r = v % t;
  switch (mode) {
    case Rounding::Down:
      if (r != 0 && v < 0) --q;
      break;
    case Rounding::Up:
      if (r != 0 && v > 0) ++q;
      break;
    case Rounding::Nearest:
      q = detail::round_div(v, t);
      break;
  }
  return Money::from_cents(detail::to_i64(q * t));
}

Money project_amount(Money value, const Decimal& rate, int years, Money to, Rounding mode) {
  if (years < 0) throw std::invalid_argument("cannot project backwards");
  return project_amount(value, std::vector<Decimal>(static_cast<std::size_t>(years), rate), to, mode);
}

Money project_amount(Money value, const std::vector<Decimal>& rates, Money to, Rounding mode) {
  Money grown = value;
  for (const Decimal& rate : rates) {
    const Decimal factor = Decimal::from_units(rate.units() + rate.denominator(), rate.scale());  // 1 + rate
    grown = multiply(grown, factor);
  }
  // No growth means no change: re-rounding a published amount that is off
  // the statutory grid (it happens) would move it with zero inflation.
  if (grown == value) return value;
  return round_to_multiple(grown, to, mode);
}

RuleSet project_rules(const RuleSet& base, int year, const ProjectionAssumptions& assumptions) {
  if (base.status_ != "published" && base.status_ != "partial") {
    throw RulesError(base.origin_ + ": can only project from a published or partial rule set (this one is " +
                     base.status_ + ")");
  }
  if (year <= base.tax_year_) {
    throw RulesError(base.origin_ + ": cannot project " + std::to_string(base.tax_year_) + " rules to " +
                     std::to_string(year) + "; the target year must be later");
  }
  check_rate("cpi_u", assumptions.cpi_u);
  check_rate("chained_cpi_u", assumptions.chained_cpi_u);
  check_rate("part_b_premium", assumptions.part_b_premium);
  check_rate("awi", assumptions.awi);
  check_rate("part_d_premium", assumptions.part_d_premium);

  const int from = base.tax_year_;
  const int years = year - from;
  const bool shifted = assumptions.varies(from, year);
  RuleSet out;
  out.origin_ = base.origin_ + " (projected to " + std::to_string(year) + ")";
  out.jurisdiction_ = base.jurisdiction_;
  out.tax_year_ = year;
  out.status_ = "projected";
  out.status_note_ = base.jurisdiction_ + " " + std::to_string(year) + " projected from " + std::to_string(from) +
                     " (" + std::to_string(years) + (years == 1 ? " year" : " years") + ") with " +
                     assumptions.describe();
  out.projected_from_ = from;
  out.references_ = base.references_;

  for (const auto& [id, rule] : base.rules_) {
    if (rule.effective_through && *rule.effective_through < year) {
      out.omitted_[id] = "expired after tax year " + std::to_string(*rule.effective_through);
      out.expired_.insert(id);
      continue;
    }
    if (rule.indexing == "none") {
      out.rules_.emplace(id, rule);
      continue;
    }
    if (rule.indexing == "not_projected") {
      out.omitted_[id] = "published values only (last published for " + std::to_string(from) + "); not projected";
      continue;
    }
    Rule r = rule;
    const json specs = rule.indexing.is_array() ? rule.indexing : json::array({rule.indexing});
    std::vector<std::string> parts;
    bool all_fixed = true;  // grown only as the statute itself says
    for (const auto& spec : specs) {
      const std::string index = spec.at("index").get<std::string>();
      const std::string round = spec.at("round").get<std::string>();
      const bool fixed = index == "fixed";
      all_fixed = all_fixed && fixed;
      const Decimal rate = fixed ? Decimal::parse(spec.at("rate").get<std::string>()) : assumptions.rate_for(index);
      std::vector<Decimal> rates;
      for (int y = from + 1; y <= year; ++y) rates.push_back(fixed ? rate : assumptions.rate_for(index, y));
      const Money to = Money::parse(spec.at("to").get<std::string>());
      const Rounding mode = parse_rounding(round);
      const auto grow = [&](json& cell) {
        if (cell.is_null()) return;
        const Money before = Money::parse(cell.get<std::string>());
        const Money after = project_amount(before, rates, to, mode);
        if (after != before) cell = after.to_string();  // unchanged values keep their published text
      };
      std::string what;
      if (spec.contains("fields")) {
        for (const auto& f : spec["fields"]) {
          const auto field = f.get<std::string>();
          what += (what.empty() ? "" : ", ") + field;
          const auto grow_row = [&](json& row) {
            if (row.is_object() && row.contains(field)) grow(row[field]);
          };
          if (r.value.is_array()) {
            for (auto& row : r.value) grow_row(row);
          } else {
            grow_row(r.value);
          }
        }
      } else {
        grow(r.value);
      }
      parts.push_back((what.empty() ? "" : what + ": ") + (fixed ? std::string("statutory ") : index + " ") +
                      percent(rate) + "/yr" + (!fixed && shifted ? " shifted by inflation by year" : "") +
                      ", rounded " + round + " to $" + to.to_string());
    }
    std::string method = "projected from " + std::to_string(from) + " over " + std::to_string(years) +
                         (years == 1 ? " year" : " years") + " (";
    for (std::size_t i = 0; i < parts.size(); ++i) method += (i ? "; " : "") + parts[i];
    r.method = method + ")";
    // A value the statute fixes exactly stays statutory; any assumed growth
    // makes it an estimate.
    r.kind = all_fixed ? "statutory" : "projected";
    r.effective_year = year;
    prepare_rule(r);
    out.rules_.emplace(id, std::move(r));
  }
  return out;
}

RuleSet resolve_rules(const std::filesystem::path& rules_dir, const std::string& jurisdiction, int year,
                      const ProjectionAssumptions& assumptions) {
  const auto dir = rules_dir / jurisdiction;
  const auto path = dir / (std::to_string(year) + ".json");
  std::string pending_note;
  if (std::filesystem::exists(path)) {
    RuleSet rs = RuleSet::load_file(path);
    require_identity(rs, jurisdiction, year);
    if (rs.status() != "pending") return rs;
    pending_note = rs.status_note();
  }

  std::vector<int> earlier;
  if (std::filesystem::is_directory(dir)) {
    for (const auto& e : std::filesystem::directory_iterator(dir)) {
      const auto stem = e.path().stem().string();
      if (e.path().extension() != ".json" || stem.empty() || stem.size() > 4 ||
          !std::all_of(stem.begin(), stem.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        continue;
      }
      const int y = std::stoi(stem);
      if (y < year) earlier.push_back(y);
    }
  }
  std::sort(earlier.rbegin(), earlier.rend());
  for (const int y : earlier) {
    RuleSet base = RuleSet::load_file(dir / (std::to_string(y) + ".json"));
    require_identity(base, jurisdiction, y);
    if (base.status() == "pending") continue;
    RuleSet out = project_rules(base, year, assumptions);
    if (!pending_note.empty()) {
      out.status_note_ += "; " + jurisdiction + " " + std::to_string(year) + " is pending (" + pending_note + ")";
    }
    return out;
  }
  throw RulesError("no " + jurisdiction + " rules for " + std::to_string(year) +
                   " and no earlier published year to project from in " + dir.string());
}

std::optional<RuleSet> RulesCache::get_varying(const std::string& jurisdiction, int year,
                                               const ProjectionAssumptions& assumptions) {
  if (assumptions.inflation_by_year.empty()) return std::nullopt;
  const RuleSet& constant = get(jurisdiction, year, assumptions);
  if (!constant.projected_from() || !assumptions.varies(*constant.projected_from(), year)) return std::nullopt;
  RuleSet out = project_rules(get(jurisdiction, *constant.projected_from(), assumptions), year, assumptions);
  // Keep a pending note (resolve_rules).
  const std::string pending = "; " + jurisdiction + " " + std::to_string(year) + " is pending (";
  if (const auto at = constant.status_note_.find(pending); at != std::string::npos) {
    out.status_note_ += constant.status_note_.substr(at);
  }
  return out;
}

const RuleSet& RulesCache::get(const std::string& jurisdiction, int year, const ProjectionAssumptions& assumptions) {
  std::string key = jurisdiction + "/" + std::to_string(year);
  for (const Decimal* d : {&assumptions.cpi_u, &assumptions.chained_cpi_u, &assumptions.part_b_premium, &assumptions.awi,
                           &assumptions.part_d_premium}) {
    key += "/" + d->to_string();
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (auto it = sets_.find(key); it != sets_.end()) return it->second;
  if (assumptions.inflation_by_year.empty()) {
    return sets_.emplace(key, resolve_rules(dir_, jurisdiction, year, assumptions)).first->second;
  }
  ProjectionAssumptions constant = assumptions;
  constant.inflation_by_year.clear();
  return sets_.emplace(key, resolve_rules(dir_, jurisdiction, year, constant)).first->second;
}

}  // namespace retiretier
