#include "retiretier/federal_tax.hpp"

#include <stdexcept>

#include "retiretier/int128.hpp"

namespace retiretier {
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

std::string federal_status_key(FilingStatus s) {
  return s == FilingStatus::QualifyingSurvivingSpouse ? "mfj" : status_key(s);
}

Schedule schedule_from_rule(Rules rules, const std::string& rule_id) {
  const Rule& rule = rules.get(rule_id);
  if (rule.unit == "table" && rule.parsed_schedule) return *rule.parsed_schedule;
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

Money federal_income_tax(Rules rules, FilingStatus status, Money taxable_income) {
  require_non_negative(taxable_income);
  return tax_from_schedule(taxable_income, schedule_from_rule(rules, "fed.brackets." + federal_status_key(status)));
}

Money standard_deduction(Rules rules, FilingStatus status, int aged_or_blind_boxes) {
  // Unmarried filers have only their own two boxes (65+, blind); married
  // filers can also count their spouse's.
  const bool unmarried = status == FilingStatus::Single || status == FilingStatus::HeadOfHousehold;
  const int max_boxes = is_married(status) ? 4 : 2;
  if (aged_or_blind_boxes < 0 || aged_or_blind_boxes > max_boxes) {
    throw std::invalid_argument("aged_or_blind_boxes must be 0-" + std::to_string(max_boxes) + " for " +
                                status_key(status));
  }
  Money total = rules.money("fed.standard_deduction." + federal_status_key(status));
  if (aged_or_blind_boxes > 0) {
    const Money extra = rules.money(unmarried ? "fed.additional_standard_deduction.unmarried"
                                              : "fed.additional_standard_deduction.married");
    total += extra * aged_or_blind_boxes;
  }
  return total;
}

Money state_tax_from_rule(Rules rules, const std::string& rule_id, Money taxable_income) {
  require_non_negative(taxable_income);
  return tax_from_schedule(taxable_income, schedule_from_rule(rules, rule_id));
}

std::string bracket_rule_id(Rules rules, FilingStatus status) {
  const std::string& j = rules.jurisdiction();
  if (j == "us-federal") return "fed.brackets." + federal_status_key(status);
  if (j == "us-wi") {
    if (status == FilingStatus::QualifyingSurvivingSpouse) {
      throw RulesError("Wisconsin has no qualifying surviving spouse status; file as single or head of household");
    }
    return "wi.brackets." + status_key(status);
  }
  throw RulesError("no income tax rate schedule is defined for jurisdiction '" + j + "'");
}

Money income_tax(Rules rules, FilingStatus status, Money taxable_income) {
  require_non_negative(taxable_income);
  return tax_from_schedule(taxable_income, schedule_from_rule(rules, bracket_rule_id(rules, status)));
}

PayrollTax payroll_tax(Rules federal_rules, FilingStatus status, const std::vector<Money>& person_wages) {
  if (federal_rules.jurisdiction() != "us-federal") {
    throw RulesError("payroll_tax needs us-federal rules, not " + federal_rules.jurisdiction());
  }
  Money total_wages;
  for (Money w : person_wages) {
    if (w < Money{}) {
      throw std::invalid_argument("wages must not be negative (got " + w.to_string() + ")");
    }
    total_wages += w;
  }
  PayrollTax out;
  if (total_wages == Money{}) return out;
  const Money oasdi_cap = federal_rules.money("ss.max_taxable_earnings");
  const Decimal oasdi_rate = federal_rules.decimal("fica.oasdi.rate");
  const Decimal medicare_rate = federal_rules.decimal("fica.medicare.rate");
  const Decimal add_rate = federal_rules.decimal("fica.additional_medicare.rate");
  const std::string thresh_id =
      status == FilingStatus::MarriedJoint     ? "fica.additional_medicare.threshold.joint"
      : status == FilingStatus::MarriedSeparate ? "fica.additional_medicare.threshold.mfs"
                                                : "fica.additional_medicare.threshold.other";
  const Money add_threshold = federal_rules.money(thresh_id);
  for (Money w : person_wages) {
    if (w == Money{}) continue;
    out.oasdi += multiply(min(w, oasdi_cap), oasdi_rate);
    out.medicare += multiply(w, medicare_rate);
  }
  if (total_wages > add_threshold) {
    out.additional_medicare = multiply(total_wages - add_threshold, add_rate);
  }
  return out;
}

}  // namespace retiretier
