#include "retiretier/early_withdrawal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

#include "retiretier/int128.hpp"

namespace retiretier {

std::string sepp_method_key(SeppMethod m) {
  switch (m) {
    case SeppMethod::Fixed: return "fixed";
    case SeppMethod::Rmd: return "rmd";
    case SeppMethod::FixedAmortization: return "fixed_amortization";
  }
  return "fixed";
}

SeppMethod parse_sepp_method(const std::string& s) {
  if (s == "fixed") return SeppMethod::Fixed;
  if (s == "rmd") return SeppMethod::Rmd;
  if (s == "fixed_amortization") return SeppMethod::FixedAmortization;
  throw std::invalid_argument("sepp.method: unknown '" + s + "' (expected fixed, rmd, or fixed_amortization)");
}

bool is_under_penalty_free_age(const Date& birth, const Decimal& penalty_free_age, int year) {
  // Flows occur at the start of the year: penalty-free age (59 1/2) must be
  // reached on or before January 1 of year.
  const std::int64_t half_years = penalty_free_age.units() * 2 / penalty_free_age.denominator();
  const std::int64_t total_months = std::int64_t{birth.year} * 12 + (birth.month - 1) + half_years * 6;
  const int reach_year = static_cast<int>(total_months / 12);
  const int reach_month = static_cast<int>(total_months % 12) + 1;
  const YearMonth at_age{reach_year, reach_month};
  return at_age > YearMonth{year, 1} || (at_age == YearMonth{year, 1} && birth.day > 1);
}

int single_life_divisor_tenths(int age) {
  // IRS Pub 590-B Appendix B, Table I (Single Life Expectancy, Treas. Reg. 1.401(a)(9)-9(b), 2022+).
  // Ages 20..75 stored in tenths of a year.
  static constexpr std::array<int, 56> kTable20To75 = {
      650, 641, 631, 621, 611, 602, 592, 582, 573, 563,  // 20..29
      553, 544, 534, 525, 515, 505, 496, 486, 477, 467,  // 30..39
      457, 448, 438, 429, 419, 410, 400, 390, 381, 371,  // 40..49
      362, 353, 343, 334, 325, 316, 306, 298, 289, 280,  // 50..59
      271, 262, 254, 245, 237, 229, 220, 212, 204, 196,  // 60..69
      188, 180, 172, 164, 156, 148                        // 70..75
  };
  if (age >= 20 && age <= 75) return kTable20To75[static_cast<std::size_t>(age - 20)];
  if (age < 20) return std::max(650, 846 - age * 10);
  return std::max(10, 148 - (age - 75) * 8);
}

Money sepp_rmd_amount(Money balance, int age) {
  if (balance <= Money{}) return Money{};
  const int tenths = single_life_divisor_tenths(age);
  const detail::i128 num = static_cast<detail::i128>(balance.cents()) * 10;
  return Money::from_cents(detail::to_i64(detail::round_div(num, tenths)));
}

Money sepp_fixed_amortization_amount(Money initial_balance, int start_age, const Decimal& interest_rate) {
  if (initial_balance <= Money{}) return Money{};
  const int tenths = single_life_divisor_tenths(start_age);
  if (interest_rate.is_zero()) {
    return sepp_rmd_amount(initial_balance, start_age);
  }
  const long double n = static_cast<long double>(tenths) / 10.0L;
  const long double r =
      static_cast<long double>(interest_rate.units()) / static_cast<long double>(interest_rate.denominator());
  const long double denom = 1.0L - std::pow(1.0L + r, -n);
  if (denom <= 0.0L) return initial_balance;
  constexpr detail::i128 kScale = 1000000000LL;
  const detail::i128 factor = static_cast<detail::i128>(std::llround((r / denom) * static_cast<long double>(kScale)));
  const detail::i128 cents = detail::round_div(static_cast<detail::i128>(initial_balance.cents()) * factor, kScale);
  return Money::from_cents(detail::to_i64(cents));
}

EarlyWithdrawalAssessment assess_early_withdrawal(const Rules& fed, bool under_59_half, Money taxable_traditional,
                                                  Money rule_of_55_cap, Money sepp_scheduled, Money roth_withdrawal,
                                                  Money roth_basis_available) {
  EarlyWithdrawalAssessment out;
  out.under_59_half = under_59_half;
  if (!under_59_half) return out;

  const Decimal rate =
      fed.has("early_withdrawal.penalty_rate") ? fed.decimal("early_withdrawal.penalty_rate") : Decimal::parse("0.10");

  if (taxable_traditional > Money{}) {
    Money rem = taxable_traditional;
    if (rule_of_55_cap > Money{}) {
      out.rule_of_55_exempt = min(rem, rule_of_55_cap);
      rem -= out.rule_of_55_exempt;
    }
    if (sepp_scheduled > Money{} && rem > Money{}) {
      out.sepp_exempt = min(rem, sepp_scheduled);
      rem -= out.sepp_exempt;
    }
    out.penalized_traditional = rem;
  }

  if (roth_withdrawal > Money{}) {
    const Money basis = max(roth_basis_available, Money{});
    out.roth_basis_withdrawn = min(roth_withdrawal, basis);
    out.roth_earnings_withdrawn = roth_withdrawal - out.roth_basis_withdrawn;
  }

  const Money penalized_total = out.penalized_traditional + out.roth_earnings_withdrawn;
  if (penalized_total > Money{}) {
    out.penalty = multiply(penalized_total, rate);
  }
  return out;
}

}  // namespace retiretier
