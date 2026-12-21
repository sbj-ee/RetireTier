#pragma once

#include <string>

#include "retiretier/date.hpp"
#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// Method for IRC 72(t)(2)(A)(iv) Substantially Equal Periodic Payments (SEPP).
enum class SeppMethod {
  Fixed,              // explicit annual_amount (e.g., pre-computed or fixed annuitization)
  Rmd,                // annual balance / IRS Single Life Expectancy divisor (Treas. Reg. 1.401(a)(9)-9(b))
  FixedAmortization,  // initial_balance amortized over IRS Single Life Expectancy at interest_rate (Notice 2022-6)
};

std::string sepp_method_key(SeppMethod m);
SeppMethod parse_sepp_method(const std::string& s);

// True if the person has NOT yet reached penalty_free_age (59 1/2) by
// January 1 of year (matching RetireTier start-of-year flow convention).
bool is_under_penalty_free_age(const Date& birth, const Decimal& penalty_free_age, int year);

// IRS Table I (Single Life Expectancy, Treas. Reg. 1.401(a)(9)-9(b), updated 2022)
// divisor for age, returned in tenths of a year (e.g. 36.2 -> 362) for exact
// integer-cent division.
int single_life_divisor_tenths(int age);

// Scheduled annual 72(t) SEPP amount in whole cents for RMD method:
// balance / single_life_divisor(age), rounded to nearest cent.
Money sepp_rmd_amount(Money balance, int age);

// Scheduled annual 72(t) SEPP amount in whole cents for Fixed Amortization:
// amortizes initial_balance over IRS Single Life Expectancy at start_age
// using annual interest_rate (default 5% per IRS Notice 2022-6).
Money sepp_fixed_amortization_amount(Money initial_balance, int start_age, const Decimal& interest_rate);

// Result of evaluating early-withdrawal penalty & exceptions for one person in a year.
struct EarlyWithdrawalAssessment {
  bool under_59_half = false;
  Money rule_of_55_exempt;        // traditional withdrawal exempted by Rule of 55
  Money sepp_exempt;              // traditional withdrawal exempted by 72(t) SEPP
  Money penalized_traditional;    // traditional withdrawal subject to 10% penalty
  Money roth_basis_withdrawn;     // Roth withdrawal covered tax/penalty-free by contribution basis
  Money roth_earnings_withdrawn;  // non-qualified Roth earnings withdrawn before 59 1/2 (taxable + 10% penalty)
  Money penalty;                  // 10% additional tax under IRC 72(t)(1)
};

// Computes early-withdrawal exemptions, non-qualified Roth earnings, and the
// IRC 72(t) additional tax using cited federal rules.
EarlyWithdrawalAssessment assess_early_withdrawal(const Rules& fed, bool under_59_half, Money taxable_traditional,
                                                  Money rule_of_55_cap, Money sepp_scheduled, Money roth_withdrawal,
                                                  Money roth_basis_available);

}  // namespace retiretier
