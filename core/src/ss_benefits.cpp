#include "retiretier/ss_benefits.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>

#include "retiretier/int128.hpp"

namespace retiretier {
namespace {

using detail::i128;

struct Fraction {
  i128 num = 0;
  i128 den = 1;
};

Fraction fraction(const nlohmann::json& j) {
  const Fraction f{j.at("numerator").get<std::int64_t>(), j.at("denominator").get<std::int64_t>()};
  if (f.num < 0 || f.den <= 0) throw RulesError("fraction must be non-negative over a positive denominator");
  return f;
}

// cents x num / den, rounded to a multiple of 10 cents, up or down.
Money times_to_dime(Money m, i128 num, i128 den, bool up) {
  if (m < Money{}) throw std::invalid_argument("Social Security amounts are not negative");
  const i128 n = static_cast<i128>(m.cents()) * num;
  const i128 d = den * 10;
  i128 q = n / d;
  if (up && q * d != n) ++q;
  return Money::from_cents(detail::to_i64(q * 10));
}

// The fraction of an amount taken off for `months` before full retirement
// age, at the first rate for the first months and the later rate after.
Fraction months_reduction(const nlohmann::json& schedule, int months) {
  const int first = schedule.at("months_at_first_rate").get<int>();
  const Fraction a = fraction(schedule.at("first_rate"));
  const Fraction b = fraction(schedule.at("later_rate"));
  const i128 m1 = std::min(months, first);
  const i128 m2 = std::max(months - first, 0);
  return Fraction{m1 * a.num * b.den + m2 * b.num * a.den, a.den * b.den};
}

AgeYM table_age(const nlohmann::json& table, const Date& birth, const char* rule) {
  for (const auto& row : table) {
    if (row.contains("born_on_or_after") && birth < Date::parse(row["born_on_or_after"].get<std::string>())) continue;
    if (row.contains("born_before") && !(birth < Date::parse(row["born_before"].get<std::string>()))) continue;
    return AgeYM{row.at("age").at("years").get<int>(), row.at("age").at("months").get<int>()};
  }
  throw RulesError(std::string(rule) + " has no row for birth date " + birth.to_string());
}

AgeYM whole_age(Rules rules, const std::string& rule_id) {
  const Decimal d = rules.decimal(rule_id);
  const std::int64_t years = d.units() / d.denominator();
  if (years * d.denominator() != d.units()) throw RulesError(rule_id + " must be whole years");
  return AgeYM{static_cast<int>(years), 0};
}

Fraction drc_rate(Rules rules, const Date& birth) {
  for (const auto& row : rules.table("ss.delayed_retirement_credit").at("rows")) {
    if (row.contains("born_on_or_after") && birth < Date::parse(row["born_on_or_after"].get<std::string>())) continue;
    if (row.contains("born_before") && !(birth < Date::parse(row["born_before"].get<std::string>()))) continue;
    return fraction(row.at("per_month"));
  }
  throw RulesError("ss.delayed_retirement_credit has no row for birth date " + birth.to_string());
}

YearMonth month_at_70(Rules rules, const Date& birth) {
  return month_reaching(birth, AgeYM{rules.table("ss.delayed_retirement_credit").at("through_age").get<int>(), 0});
}

// PIA plus delayed retirement credits for `credits` months.
Money with_credits(Rules rules, const Date& birth, Money pia, int credits) {
  if (credits <= 0) return pia;
  const Fraction r = drc_rate(rules, birth);
  return pia + times_to_dime(pia, r.num * credits, r.den, false);
}

}  // namespace

std::string AgeYM::to_string() const {
  return months == 0 ? std::to_string(years) : std::to_string(years) + "y" + std::to_string(months) + "m";
}

AgeYM parse_age_ym(std::string_view text) {
  const auto bad = [&] { return std::invalid_argument("age \"" + std::string(text) + "\": write 67 or 66y6m"); };
  AgeYM age;
  const char* p = text.data();
  const char* end = p + text.size();
  auto r = std::from_chars(p, end, age.years);
  if (r.ec != std::errc{} || r.ptr == p) throw bad();
  p = r.ptr;
  if (p != end) {
    if (*p != 'y') throw bad();
    ++p;
    r = std::from_chars(p, end, age.months);
    if (r.ec != std::errc{} || r.ptr == p || r.ptr + 1 != end || *r.ptr != 'm') throw bad();
  }
  if (age.years < 0 || age.months < 0 || age.months > 11) throw bad();
  return age;
}

YearMonth add_months(YearMonth ym, int months) {
  const int index = ym.year * 12 + (ym.month - 1) + months;
  const int year = index >= 0 ? index / 12 : (index - 11) / 12;
  return YearMonth{year, index - year * 12 + 1};
}

int months_between(YearMonth from, YearMonth to) { return (to.year - from.year) * 12 + (to.month - from.month); }

YearMonth month_reaching(const Date& birth, AgeYM age) {
  const YearMonth birthday = add_months(YearMonth{birth.year, birth.month}, age.total_months());
  // The day before a birthday on the 1st falls in the month before.
  return birth.day == 1 ? birthday.previous() : birthday;
}

AgeYM full_retirement_age(Rules rules, const Date& birth) {
  return table_age(rules.table("ss.full_retirement_age"), birth, "ss.full_retirement_age");
}

AgeYM survivor_full_retirement_age(Rules rules, const Date& birth) {
  return table_age(rules.table("ss.survivor_full_retirement_age"), birth, "ss.survivor_full_retirement_age");
}

YearMonth retirement_entitlement_month(Rules rules, const Date& birth, AgeYM claim_age) {
  const AgeYM earliest = whole_age(rules, "ss.earliest_age.retirement");
  const AgeYM latest{rules.table("ss.delayed_retirement_credit").at("through_age").get<int>(), 0};
  if (claim_age < earliest || latest < claim_age) {
    throw std::invalid_argument("claiming age " + claim_age.to_string() + ": " + earliest.to_string() + " to " +
                                latest.to_string());
  }
  const YearMonth month = month_reaching(birth, claim_age);
  const YearMonth fra = month_reaching(birth, full_retirement_age(rules, birth));
  if (!(month < fra)) return month;
  // 62 throughout the month: reached on the 1st (born on the 2nd), or
  // otherwise from the month after the one in which 62 is reached.
  YearMonth first = month_reaching(birth, earliest);
  if (birth.day != 2) first = add_months(first, 1);
  return std::max(month, first);
}

Money retirement_benefit(Rules rules, const Date& birth, Money pia, YearMonth entitlement, YearMonth month) {
  if (month < entitlement) return Money{};
  const YearMonth fra = month_reaching(birth, full_retirement_age(rules, birth));
  if (entitlement < fra) {
    const Fraction f = months_reduction(rules.table("ss.age_reduction").at("retirement"), months_between(entitlement, fra));
    return pia - times_to_dime(pia, f.num, f.den, true);
  }
  const YearMonth at_70 = month_at_70(rules, birth);
  const int credits = months_between(fra, std::min(entitlement, at_70));
  int counted = credits;
  if (month.year == entitlement.year && entitlement != at_70) {
    // Only credits through December of the year before filing, until January.
    counted = std::max(0, months_between(fra, std::min(entitlement, YearMonth{entitlement.year, 1})));
  }
  return with_credits(rules, birth, pia, counted);
}

Money spouse_benefit_excess(Rules rules, const Date& birth, Money own_pia, YearMonth own_entitlement,
                            Money other_pia, YearMonth other_entitlement, YearMonth month) {
  const YearMonth start = std::max(own_entitlement, other_entitlement);
  if (month < start) return Money{};
  const Money half = times_to_dime(other_pia, rules.decimal("ss.spouse_benefit_share").units(),
                                   rules.decimal("ss.spouse_benefit_share").denominator(), false);
  const YearMonth fra = month_reaching(birth, full_retirement_age(rules, birth));
  if (!(own_entitlement < fra)) {
    // Own benefit unreduced (perhaps with credits): the spouse's benefit is
    // not reduced either, and pays only what exceeds the own benefit.
    const Money own = retirement_benefit(rules, birth, own_pia, own_entitlement, month);
    return half > own ? half - own : Money{};
  }
  if (!(half > own_pia)) return Money{};
  const Money excess = half - own_pia;
  if (!(start < fra)) return excess;
  const Fraction f = months_reduction(rules.table("ss.age_reduction").at("spouse"), months_between(start, fra));
  return excess - times_to_dime(excess, f.num, f.den, true);
}

YearMonth earliest_survivor_month(Rules rules, const Date& survivor_birth, YearMonth death) {
  return std::max(death, month_reaching(survivor_birth, whole_age(rules, "ss.earliest_age.survivor")));
}

Money survivor_benefit(Rules rules, const Date& survivor_birth, YearMonth survivor_entitlement,
                       const DeceasedRecord& d) {
  if (survivor_entitlement < earliest_survivor_month(rules, survivor_birth, d.death)) {
    throw std::invalid_argument("survivor benefits start at 60, from the month of death");
  }
  const YearMonth fra = month_reaching(d.birth, full_retirement_age(rules, d.birth));
  const YearMonth at_70 = month_at_70(rules, d.birth);
  Money original = d.pia;
  std::optional<Money> limit;
  const bool claimed = d.entitlement && *d.entitlement < d.death;
  if (claimed && *d.entitlement < fra) {
    // They took reduced benefits: the limit (RIB LIM).
    const Money own = retirement_benefit(rules, d.birth, d.pia, *d.entitlement, add_months(d.death, -1));
    const Decimal share = rules.decimal("ss.survivor_limit_share");
    const Money floor = times_to_dime(d.pia, share.units(), share.denominator(), false);
    limit = std::max(own, floor);
  } else {
    // Every credit earned, up to the month of death (404.313(e)(1)).
    const YearMonth stop = std::min({claimed ? *d.entitlement : d.death, d.death, at_70});
    original = with_credits(rules, d.birth, d.pia, std::max(0, months_between(fra, stop)));
  }
  Money benefit = reduced_survivor_benefit(rules, survivor_birth, survivor_entitlement, original);
  if (limit && benefit > *limit) benefit = *limit;
  return benefit;
}

Money reduced_survivor_benefit(Rules rules, const Date& survivor_birth, YearMonth survivor_entitlement, Money amount) {
  const YearMonth sfra = month_reaching(survivor_birth, survivor_full_retirement_age(rules, survivor_birth));
  if (!(survivor_entitlement < sfra)) return amount;
  const auto& s = rules.table("ss.age_reduction").at("survivor");
  const Fraction max = fraction(s.at("maximum"));
  const YearMonth from = month_reaching(survivor_birth, AgeYM{s.at("from_age").get<int>(), 0});
  const int span = months_between(from, sfra);
  const int early = std::min(months_between(survivor_entitlement, sfra), span);
  return amount - times_to_dime(amount, max.num * early, max.den * span, true);
}

SurvivorFromBenefit survivor_benefit_from_benefit(Rules rules, const Date& survivor_birth,
                                                  YearMonth survivor_entitlement, const Date& deceased_birth,
                                                  Money benefit, YearMonth entitlement, bool claimed,
                                                  YearMonth death) {
  if (benefit < Money{}) throw std::invalid_argument("Social Security amounts are not negative");
  const YearMonth fra = month_reaching(deceased_birth, full_retirement_age(rules, deceased_birth));
  const YearMonth at_70 = month_at_70(rules, deceased_birth);
  YearMonth first = month_reaching(deceased_birth, whole_age(rules, "ss.earliest_age.retirement"));
  if (deceased_birth.day != 2) first = add_months(first, 1);
  entitlement = std::clamp(entitlement, std::min(first, fra), at_70);
  SurvivorFromBenefit out;
  // The PIA: the benefit over the share of the PIA it pays at that age, to the nearest cent.
  i128 num = 1;
  i128 den = 1;
  if (entitlement < fra) {
    const Fraction f = months_reduction(rules.table("ss.age_reduction").at("retirement"), months_between(entitlement, fra));
    num = f.den;
    den = f.den - f.num;
  } else {
    const Fraction r = drc_rate(rules, deceased_birth);
    num = r.den;
    den = r.den + r.num * months_between(fra, entitlement);
  }
  out.pia = Money::from_cents(detail::to_i64(detail::round_div(static_cast<i128>(benefit.cents()) * num, den)));
  if (claimed && !(entitlement < fra)) {
    out.original = benefit;
  } else if (claimed) {
    out.original = out.pia;
  } else {
    out.original = with_credits(rules, deceased_birth, out.pia, std::max(0, months_between(fra, std::min(death, at_70))));
  }
  out.paid = reduced_survivor_benefit(rules, survivor_birth, survivor_entitlement, out.original);
  if (claimed && entitlement < fra) {
    const Decimal share = rules.decimal("ss.survivor_limit_share");
    const Money limit = std::max(benefit, times_to_dime(out.pia, share.units(), share.denominator(), false));
    if (out.paid > limit) {
      out.paid = limit;
      out.limited = true;
    }
  }
  return out;
}

Money apply_cola(Money pia, const Decimal& cola) {
  const i128 den = cola.denominator();
  if (den + cola.units() < 0) throw std::invalid_argument("COLA below -100%");
  return times_to_dime(pia, den + cola.units(), den, false);
}

Money round_down_to_dime(Money m) { return times_to_dime(m, 1, 1, false); }

Money round_down_to_dollar(Money m) {
  if (m < Money{}) throw std::invalid_argument("Social Security amounts are not negative");
  return Money::from_cents(m.cents() / 100 * 100);
}

}  // namespace retiretier
