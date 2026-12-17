#pragma once

#include <optional>
#include <string>
#include <vector>

#include "retiretier/date.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/irmaa.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// One person on the return.
struct Filer {
  Date birth;
  bool blind = false;
};

// A household's income for one tax year. All amounts are for the whole
// return and must be non-negative, except the two capital gain amounts.
struct HouseholdIncome {
  Money wages;
  Money taxable_interest;
  Money us_government_interest;  // part of taxable_interest from U.S. obligations (not taxed by Wisconsin)
  Money tax_exempt_interest;     // not taxed, but counts toward SS and IRMAA
  Money tax_exempt_interest_wi_exempt;  // part of tax_exempt_interest also exempt for Wisconsin
                                        // (only specific bonds; Schedule AD line 1). The rest is
                                        // taxed by Wisconsin.
  Money pensions_annuities;      // taxable amount
  Money ira_distributions;       // gross traditional IRA / 401(k) withdrawals, incl. QCDs
  Money qualified_charitable_distributions;  // part of ira_distributions paid to charity
  Money roth_conversions;        // fully taxable (no after-tax basis assumed)
  Money roth_distributions;      // Roth IRA withdrawals: not taxed, but household income for
                                 // Wisconsin's homestead credit
  Money other_ordinary_income;   // anything else taxed at ordinary rates
  Money ordinary_dividends;      // Form 1040 line 3b, all dividends
  Money qualified_dividends;     // line 3a, the part of ordinary_dividends taxed at capital gain rates
  // Net gain (or, negative, loss) for the year within each holding period,
  // before carryovers: Schedule D lines 1a-5 and 8a-13. Long-term includes
  // capital gain distributions.
  Money long_term_capital_gains;
  Money short_term_capital_gains;  // a net short-term gain is taxed at ordinary rates
  // Capital loss carryovers from last year, as positive amounts (Schedule D
  // lines 6 and 14; see HouseholdTax for this year's).
  Money capital_loss_carryover_short;
  Money capital_loss_carryover_long;
  // Wisconsin keeps its own carryovers (Schedule WD lines 7 and 16).
  Money wi_capital_loss_carryover_short;
  Money wi_capital_loss_carryover_long;
  Money social_security_benefits;  // net benefits, all SSA-1099s (box 5)
  Money adjustments;             // Schedule 1 adjustments to income
};

// Expenses that can be deducted on federal Schedule A, for the whole
// return; all non-negative. Wisconsin's credits use them too: the school
// property tax credit (property_tax) and the itemized deduction credit
// (Schedule 1: medical_expenses, mortgage_interest, charitable_gifts).
// Cash gifts to public charities over the 60%-of-AGI limit in their
// contribution year (with what the 0.5% floor disallowed that year),
// treated as paid in each of the next 5 years, oldest first, until used
// (IRC 170(b)(1)(G)(ii), (d)(1)).
struct CharitableCarryover {
  int year = 0;  // the contribution year
  Money amount;  // what is left of it
};

struct DeductibleExpenses {
  // Schedule A line 1: medical and dental expenses before the 7.5% AGI
  // floor, health insurance premiums included (Medicare Part B and D,
  // Medigap, Marketplace premiums after the premium tax credit).
  Money medical_expenses;
  // The part of medical_expenses that is medical care insurance the
  // household paid itself (not by an employer or pre-tax): Medicare Part B
  // and D premiums (IRMAA included), Medigap, dental and vision insurance,
  // Marketplace premiums after the premium tax credit. Not long-term care
  // insurance. Wisconsin subtracts it (Schedule SB line 6); federal
  // Schedule A treats it as any other medical expense.
  Money medical_insurance;
  // Line 5a: state and local income taxes paid in the year.
  Money state_income_tax;
  // Line 5b: real estate taxes. Wisconsin's school property tax credit
  // counts them on the principal dwelling.
  Money property_tax;
  // Line 8a: home mortgage interest (Wisconsin: not on a second home
  // outside Wisconsin).
  Money mortgage_interest;
  // Line 11: gifts to charity by cash or check, to public charities (not
  // a donor advised fund or supporting organization, which the
  // non-itemizer deduction excludes). QCDs are not gifts here: they are
  // excluded from income instead.
  Money charitable_gifts;
  // Line 14: carryovers from earlier years, by contribution year (each in
  // the last 5 years before this one).
  std::vector<CharitableCarryover> charitable_carryover;
  // Wisconsin's own carryovers, figured under the IRC as Wisconsin adopts
  // it (s. 71.01(6)(n); Schedule I Part II line 1c): its limits differ, so
  // its carryovers can too. Only the Wisconsin itemized deduction credit
  // uses them.
  std::vector<CharitableCarryover> wi_charitable_carryover;
  // Wisconsin's deductible mortgage interest, when its limits allow a
  // different amount (the IRC as amended to December 31, 2022: interest on
  // up to $1,000,000 of acquisition debt and $100,000 of home equity debt
  // from 2026, no mortgage insurance premiums). Not given: mortgage_interest.
  // Only the Wisconsin itemized deduction credit uses it.
  std::optional<Money> wi_mortgage_interest;
  Money charitable_carryover_total() const { return total_of(charitable_carryover); }
  Money wi_charitable_carryover_total() const { return total_of(wi_charitable_carryover); }
  static Money total_of(const std::vector<CharitableCarryover>& carryover) {
    Money total;
    for (const auto& c : carryover) total += c.amount;
    return total;
  }
  bool any() const {
    return medical_expenses > Money{} || state_income_tax > Money{} || property_tax > Money{} ||
           mortgage_interest > Money{} || charitable_gifts > Money{} || charitable_carryover_total() > Money{};
  }
};

// Rent for Wisconsin's school property tax credit (s. 71.07(9)): rent paid
// in the year for the principal dwelling; non-negative. Property tax and
// the itemized deduction credit's amounts are in DeductibleExpenses.
struct WisconsinCreditInputs {
  Money rent_heat_included;
  Money rent_heat_not_included;
  // Per-spouse qualified earned income (taxable wages, W-2 Box 1 after
  // pre-tax 401(k) deferrals) for Wisconsin's married-couple credit
  // (s. 71.07(6), Form 1 line 18).
  Money primary_earned_income;
  Money spouse_earned_income;
  bool any() const {
    return rent_heat_included > Money{} || rent_heat_not_included > Money{} ||
           (primary_earned_income > Money{} && spouse_earned_income > Money{});
  }
};

struct HouseholdYear {
  int tax_year = 0;
  Filing filing;
  Filer primary;
  std::optional<Filer> spouse;  // required for, and only for, married filing jointly
  HouseholdIncome income;
  // A Schedule A total figured elsewhere, used as is when larger than the
  // standard deduction. Not with expenses, from which federal_household_tax
  // figures Schedule A itself.
  std::optional<Money> itemized_deductions;
  DeductibleExpenses expenses;
  WisconsinCreditInputs wi_credit_inputs;
};

// Schedule A (Form 1040) as figured from DeductibleExpenses, 2026 and later
// (P.L. 119-21). Line numbers are the 2026 form's.
struct ScheduleA {
  Money medical_expenses;  // line 1
  Money medical_floor;     // line 3: 7.5% of AGI
  Money medical;           // line 4
  Money taxes;             // line 5d: state income tax + real estate tax
  // The SALT limit after the phase-down (State and Local Tax Deduction
  // Worksheet line 10's cap: $40,400 in 2026 less 30% of MAGI over
  // $505,000, not below $10,000; half married filing separately). Zero
  // when there are no taxes, as the gift limit and floor are with no gifts.
  Money taxes_limit;
  Money taxes_deducted;  // line 5e (and 7)
  Money interest;        // line 10
  // Gifts (line 11) within 60% of AGI, then carryovers from earlier years
  // within what is left of it (line 14), less the 0.5% floor (Charitable
  // Contribution Limitation Worksheet): line 15. Gifts over 60% of AGI
  // carry over five years. The carryover is figured the same whether or not
  // the household itemizes: in a standard deduction year it is still used
  // up as if it had (Reg. 1.170A-10(b)(2)).
  Money gifts;              // line 11 before the limit: the year's cash gifts
  Money gifts_over_limit;   // the part over 60% of AGI, not deducted this year
  Money gifts_carryover_in;    // carryovers available from earlier years
  Money gifts_carryover_used;  // line 14: treated as paid this year
  Money gifts_carryover_expired;  // left of the oldest year's, which cannot go further
  Money gifts_floor;        // worksheet line 6: 0.5% of AGI
  // Disallowed by the floor and carried over with the excess (only in a year
  // whose gifts are over the limit, IRC 170(d)(1)(C)).
  Money gifts_floor_carried;
  Money gifts_deducted;     // line 15
  std::vector<CharitableCarryover> gifts_carryover_next;  // to next year, oldest first
  Money total_before_limit;  // Itemized Deduction Worksheet line 1
  // IRC 68 (Itemized Deduction Worksheet lines 2-8): 5.4% of the smaller of
  // the total and AGI less the senior deduction over where the 37% bracket
  // starts.
  Money overall_limitation;
  Money total;  // line 18
};

// Form 6251 (2025 form; IRC 55-56), as far as a plan's income goes. Line
// numbers in comments. All zero when the year's rules have no AMT amounts.
struct AlternativeMinimumTax {
  // Line 1b: AGI less the deductions other than the senior deduction (it
  // is added back, as a personal exemption); negative when they are more.
  Money income_before_adjustments;
  // Line 2a: the state and local taxes deducted on Schedule A when
  // itemizing (IRC 56(b)(1)(A)(ii)), else the standard deduction (IRC
  // 56(b)(1)(D)). Not the non-itemizer charitable deduction (line 12f): it
  // is not the IRC 63(c) standard deduction, so it stays allowed. A given
  // itemized_deductions total is taken to hold no taxes.
  Money taxes_or_standard_deduction;
  // Line 3, subtracted: the IRC 68 limitation on itemized deductions, which
  // does not apply for AMT (IRC 56(b)(1)(E)).
  Money overall_limitation;
  // Married filing separately: what IRC 55(d)(2) adds to AMT income over the
  // point where the exemption is gone (the phase-out rate on the excess, at
  // most the exemption).
  Money separate_return_addition;
  Money amti;            // line 4
  Money exemption;       // line 5: after the phase-out
  Money taxable_excess;  // line 6
  // Line 7 (Part III line 40 with qualified dividends or a net capital
  // gain: those taxed at the regular 0/15/20% rates, the rest at 26/28%).
  Money tentative_minimum_tax;
  Money regular_tax;  // line 10: Form 1040 line 16 (no credits are modeled)
  Money amt;          // line 11: tentative minimum tax over regular tax
};

// Every step from income to tax, as on Form 1040.
struct HouseholdTax {
  // Schedule D: net short-term (line 7) and long-term (line 15) gain or
  // loss after carryovers, and their total (line 16).
  Money net_short_term;
  Money net_long_term;
  Money net_capital_gain_or_loss;
  // Form 1040 line 7: the net gain, or the loss allowed this year (Schedule
  // D line 21: at most $3,000, $1,500 married filing separately).
  Money capital_gain_or_loss;
  // Capital Loss Carryover Worksheet: what carries to next year.
  Money capital_loss_carryover_short_next;
  Money capital_loss_carryover_long_next;
  Money income_before_social_security;  // all income but Social Security, QCDs excluded
  Money provisional_income;             // Pub. 915 Worksheet 1 line 8
  Money taxable_social_security;
  Money agi;
  Money standard_deduction;
  // Schedule A, when the household has deductible expenses (not with a
  // given itemized_deductions total).
  std::optional<ScheduleA> schedule_a;
  // Form 1040 line 12f: the charitable deduction for those who do not
  // itemize (IRC 170(p), 2026 on): cash gifts up to $1,000 ($2,000 joint).
  // Zero when itemizing.
  Money charitable_deduction;
  // Itemized: Schedule A exceeded the standard deduction (plus line 12f),
  // or itemized_for_amt.
  bool itemized = false;
  // Itemized although Schedule A was smaller, because with AMT owed it left
  // less tax in all (IRC 63(e); Form 6251 instructions: the standard
  // deduction is not allowed for AMT, Schedule A's other lines are).
  bool itemized_for_amt = false;
  Money deduction;        // line 12e: the standard deduction or the itemized total
  int senior_qualified_individuals = 0;
  Money senior_deduction;
  Money taxable_income;
  // Qualified Dividends and Capital Gain Tax Worksheet (Form 1040 line 16):
  // taxable income splits into ordinary income (rate schedule) and
  // preferential income (qualified dividends + the smaller of net long-term
  // gain and net gain, when both are gains) stacked
  // on top of it, taxed at 0%, 15% and 20%.
  Money ordinary_taxable_income;  // worksheet line 5
  Money preferential_income;      // line 10: the part of taxable income taxed at 0/15/20
  Money taxed_at_0;               // line 9
  Money taxed_at_15;              // line 17
  Money taxed_at_20;              // line 20
  Money federal_income_tax;       // line 16: regular tax (worksheet line 25)
  // Net investment income tax (Form 8960): 3.8% of the lesser of net
  // investment income and MAGI over the threshold.
  Money net_investment_income;  // taxable interest + dividends + line 7 (an allowed loss reduces it), not below 0
  Money niit;
  AlternativeMinimumTax amt;  // Form 6251; amt.amt is Schedule 2 line 2
  Money total_federal_tax() const { return federal_income_tax + amt.amt + niit; }
  // AGI + tax-exempt interest: what SSA uses for IRMAA two years later.
  Money irmaa_magi;
  MagiRecord irmaa_record() const { return MagiRecord{irmaa_magi, filing}; }
  Filing filing;
};

// Throws std::invalid_argument for inconsistent household input (see
// federal_household_tax).
void validate_household(const HouseholdYear& household);

// Federal income tax for one household year, using the federal rules for
// that year (load or resolve them for household.tax_year). Steps:
//   1. capital gains and losses (Schedule D): each holding period less its
//      carryover, then netted; a net loss is allowed up to $3,000 ($1,500
//      married filing separately) and the rest carries over
//      income = wages + interest + dividends + Form 1040 line 7 + pensions
//      + (IRA - QCD) + Roth conversions + other
//   2. taxable Social Security (Pub. 915 Worksheet 1), with tax-exempt
//      interest counted
//   3. AGI = ordinary income + taxable SS - adjustments
//   4. senior deduction (2025-2028) on MAGI = AGI
//   5. deduction: the standard deduction (65+/blind amounts included) plus
//      the non-itemizer charitable deduction, or Schedule A from
//      household.expenses (medical over 7.5% of AGI; state income and real
//      estate taxes within the SALT limit; mortgage interest; gifts within
//      60% of AGI over 0.5% of AGI; less the IRC 68 limitation), whichever
//      is larger (a tie takes the standard deduction); with AMT owed,
//      Schedule A even when smaller if that leaves less tax in all
//   6. taxable income = AGI - deduction - non-itemizer charitable deduction
//      - senior deduction, not below 0
//   7. regular tax: the rate schedule on ordinary taxable income, plus
//      0/15/20% on qualified dividends and net capital gain stacked on
//      top (Qualified Dividends and Capital Gain Tax Worksheet)
//   8. AMT (Form 6251): taxable income plus the senior deduction and the
//      taxes deducted (or the standard deduction), less the IRC 68
//      limitation; the exemption less 50% of that over the threshold; 26%
//      and 28% on the rest, qualified dividends and net capital gain at
//      their regular rates; what that is over regular tax
//   9. NIIT on the lesser of net investment income and AGI over the
//      threshold (IRA distributions and Social Security are not investment
//      income; no deductions are allocated against it; the allowed capital
//      loss reduces it, Reg. 1.1411-4(d)(3) Example 1)
//  10. IRMAA MAGI = AGI + tax-exempt interest
//  11. carryovers to next year (Capital Loss Carryover Worksheet, from
//      taxable income before the zero floor)
// Out of scope so far, so not computed: 25%/28% gains (collectibles,
// unrecaptured section 1250 gain), credits (the minimum tax credit among
// them), AMT items a plan does not have (private activity bond interest,
// incentive stock options, depreciation, net operating losses, the AMT
// foreign tax credit), the QCD annual limit and age test, after-tax IRA
// basis, foreign income exclusions, and on Schedule A: general sales
// taxes, personal property taxes, mortgage interest limits, investment
// interest, gifts of property, casualty losses and other itemized
// deductions. State tax is separate: see wisconsin_tax.hpp. Throws
// std::invalid_argument for inconsistent input (negative
// amounts, QCDs above IRA distributions, a spouse on a non-joint return, a
// joint return without one) and RulesError if the rules do not match
// household.tax_year or are not federal.
HouseholdTax federal_household_tax(Rules federal_rules, const HouseholdYear& household);

// Schedule A alone (2026 form), from the household's expenses: what
// federal_household_tax figures at step 5. `agi` is the return's AGI and
// `senior_deduction` its senior deduction (Form 1040 line 13b), which the
// IRC 68 limitation subtracts from AGI. Neither depends on the expenses.
// The household is not validated here.
ScheduleA figure_schedule_a(Rules federal_rules, const HouseholdYear& household, Money agi, Money senior_deduction);

// Cash gifts to public charities within a limit (a share of the
// contribution base), then carryovers, oldest first, within what the
// year's own gifts leave of it (IRC 170(d)(1)(A)). What is left of the
// oldest year's, `carryover_years` back, expires. Federal Schedule A and
// Wisconsin's Schedule I line 1c each apply their own limit. The year's
// excess is in over_limit; the caller adds it to what carries on.
struct GiftLimit {
  Money allowed;            // the year's gifts within the limit
  Money over_limit;         // the rest of them
  Money carryover_in;       // available from earlier years
  Money carryover_used;     // treated as paid this year
  Money carryover_expired;  // left of the oldest year's
  std::vector<CharitableCarryover> carryover_next;  // left of the others, oldest first
};
GiftLimit gifts_within_limit(Money gifts, const std::vector<CharitableCarryover>& carryover, Money limit, int tax_year,
                             int carryover_years, const std::string& what);

}  // namespace retiretier
