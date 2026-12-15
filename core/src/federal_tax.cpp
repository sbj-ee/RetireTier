#include "tierline/federal_tax.hpp"

#include <stdexcept>

#include "tierline/int128.hpp"

namespace tierline {
namespace {
constexpr int kCommonScale = Decimal::kMaxScale;

std::int64_t pow10(int n) {
  std::int64_t v = 1;
  for (int i = 0; i < n; ++i) v *= 10;
  return v;
}

// Rate expressed in units of 10^-9 so brackets can be summed exactly.
detail::i128 rate_nano(const Decimal& rate) {
  return static_cast<detail::i128>(rate.units()) * pow10(kCommonScale - rate.scale());
}
}  // namespace

std::string status_key(FilingStatus s) {
  switch (s) {
    case FilingStatus::Single: return "single";
    case FilingStatus::MarriedJoint: return "mfj";
    case FilingStatus::MarriedSeparate: return "mfs";
    case FilingStatus::HeadOfHousehold: return "hoh";
  }
  throw std::logic_error("unknown filing status");
}

FilingStatus parse_filing_status(const std::string& key) {
  if (key == "single") return FilingStatus::Single;
  if (key == "mfj") return FilingStatus::MarriedJoint;
  if (key == "mfs") return FilingStatus::MarriedSeparate;
  if (key == "hoh") return FilingStatus::HeadOfHousehold;
  throw std::invalid_argument("unknown filing status '" + key + "'");
}

Schedule schedule_from_rule(const RuleSet& rules, const std::string& rule_id) {
  const auto& t = rules.table(rule_id);
  if (!t.is_array() || t.empty()) throw RulesError("bracket table '" + rule_id + "' is empty");
  Schedule s;
  for (const auto& row : t) {
    Bracket b{Money::parse(row.at("over").get<std::string>()),
              Decimal::parse(row.at("rate").get<std::string>())};
    if (!s.empty() && b.start <= s.back().start) {
      throw RulesError("bracket table '" + rule_id + "' is not strictly ascending");
    }
    s.push_back(b);
  }
  if (s.front().start != Money{}) throw RulesError("bracket table '" + rule_id + "' must start at 0");
  return s;
}

Money tax_from_schedule(Money taxable_income, const Schedule& schedule) {
  if (taxable_income <= Money{}) return Money{};
  detail::i128 total = 0;  // cents * 10^-9
  for (std::size_t i = 0; i < schedule.size(); ++i) {
    const Money lo = schedule[i].start;
    if (taxable_income <= lo) break;
    const Money hi = i + 1 < schedule.size() ? min(taxable_income, schedule[i + 1].start) : taxable_income;
    total += static_cast<detail::i128>((hi - lo).cents()) * rate_nano(schedule[i].rate);
  }
  return Money::from_cents(detail::to_i64(detail::round_div(total, pow10(kCommonScale))));
}

Money bracket_base_amount(const Schedule& schedule, std::size_t i) {
  return tax_from_schedule(schedule.at(i).start, schedule);
}

Money tax_table_amount(Money taxable_income, const Schedule& schedule) {
  if (taxable_income < Money{} || taxable_income >= Money::dollars(100000)) {
    throw std::out_of_range("the Tax Table covers taxable income from $0 to under $100,000");
  }
  const std::int64_t d = taxable_income.cents() / 100;  // whole dollars
  std::int64_t lo = 0;
  std::int64_t hi = 0;
  if (d < 5) {
    lo = 0, hi = 5;
  } else if (d < 15) {
    lo = 5, hi = 15;
  } else if (d < 25) {
    lo = 15, hi = 25;
  } else if (d < 3000) {
    lo = d / 25 * 25, hi = lo + 25;
  } else {
    lo = d / 50 * 50, hi = lo + 50;
  }
  const Money midpoint = Money::from_cents((lo + hi) * 50);
  return tax_from_schedule(midpoint, schedule).round_to_dollar();
}

namespace {
void require_non_negative(Money taxable_income) {
  if (taxable_income < Money{}) {
    throw std::invalid_argument("taxable income must not be negative (got " + taxable_income.to_string() + ")");
  }
}
}  // namespace

Money federal_income_tax(const RuleSet& rules, FilingStatus status, Money taxable_income) {
  require_non_negative(taxable_income);
  return tax_from_schedule(taxable_income, schedule_from_rule(rules, "fed.brackets." + status_key(status)));
}

Money standard_deduction(const RuleSet& rules, FilingStatus status, int aged_or_blind_boxes) {
  // Unmarried filers have only their own two boxes (65+, blind); married
  // filers can also count their spouse's.
  const bool unmarried = status == FilingStatus::Single || status == FilingStatus::HeadOfHousehold;
  const int max_boxes = unmarried ? 2 : 4;
  if (aged_or_blind_boxes < 0 || aged_or_blind_boxes > max_boxes) {
    throw std::invalid_argument("aged_or_blind_boxes must be 0-" + std::to_string(max_boxes) + " for " +
                                status_key(status));
  }
  Money total = rules.money("fed.standard_deduction." + status_key(status));
  if (aged_or_blind_boxes > 0) {
    const Money extra = rules.money(unmarried ? "fed.additional_standard_deduction.unmarried"
                                              : "fed.additional_standard_deduction.married");
    total += extra * aged_or_blind_boxes;
  }
  return total;
}

Money state_tax_from_rule(const RuleSet& rules, const std::string& rule_id, Money taxable_income) {
  require_non_negative(taxable_income);
  return tax_from_schedule(taxable_income, schedule_from_rule(rules, rule_id));
}

std::string bracket_rule_id(const RuleSet& rules, FilingStatus status) {
  const std::string& j = rules.jurisdiction();
  if (j == "us-federal") return "fed.brackets." + status_key(status);
  if (j == "us-wi") return "wi.brackets." + status_key(status);
  throw RulesError("no income tax rate schedule is defined for jurisdiction '" + j + "'");
}

Money income_tax(const RuleSet& rules, FilingStatus status, Money taxable_income) {
  require_non_negative(taxable_income);
  return tax_from_schedule(taxable_income, schedule_from_rule(rules, bracket_rule_id(rules, status)));
}

}  // namespace tierline
