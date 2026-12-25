#pragma once

#include <string>

#include <optional>

#include "retiretier/decimal.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// Choices where the law is open to reading. Each default is the plain
// reading of the statute, and each is reported so a result never hides it.
struct WisconsinOptions {
  // s. 71.05(6)(b)54m. covers "payments or distributions received ... from
  // an individual retirement account established under 26 USC 408". A Roth
  // conversion is a taxable distribution from a traditional IRA, so by that
  // wording it qualifies; neither DOR's instructions nor Pub. 126 address
  // conversions specifically. Set false for the conservative reading.
  bool roth_conversions_qualify_for_retirement_subtraction = true;
};

struct WisconsinTax {
  std::string jurisdiction = "us-wi";
  Money federal_agi;
  // Additions (Schedule AD): federally tax-exempt interest Wisconsin taxes.
  Money addition_state_municipal_interest;
  // Subtractions (Schedule SB).
  Money subtraction_social_security;       // line 4: all taxable Social Security
  Money subtraction_us_government_interest;  // line 2
  // Schedule WD: net short-term (line 8) and long-term (line 17) gain or
  // loss after Wisconsin's own carryovers, and their total (line 18).
  Money wd_net_short_term;
  Money wd_net_long_term;
  Money wd_net_gain_or_loss;
  Money subtraction_capital_gain;          // line 20: 30% of the smaller of lines 17 and 18 (gains)
  Money ordinary_income;                   // line 28(c): Wisconsin income without capital gains and losses
  Money capital_gain_or_loss;              // line 27 (gain after the exclusion) or -line 28 (allowed loss)
  // Part IV: Wisconsin's gain or loss less federal Form 1040 line 7; added
  // to (positive, Schedule AD line 2) or subtracted from (negative,
  // Schedule SB line 5) federal AGI.
  Money capital_gain_adjustment;
  // Part V: Wisconsin carryovers to next year.
  Money capital_loss_carryover_short_next;
  Money capital_loss_carryover_long_next;
  Money qualifying_retirement_income;      // pensions + (IRA - QCD) [+ conversions]
  Money retirement_subtraction_limit;      // $0, $24,000 or $48,000
  Money subtraction_retirement;            // line 16, age 67+
  // Line 6: medical care insurance paid (after the premium tax credit), up
  // to Wisconsin income without it.
  Money subtraction_medical_care_insurance;
  Money wisconsin_income;
  Money standard_deduction;  // sliding scale on Wisconsin income
  Money exemptions;          // $700 per person, + $250 per person 65+
  Money taxable_income;
  Money tax_before_credits;  // Form 1 line 12
  // Credits (only when the 67+ subtraction is not claimed). Schedule 1:
  // medical expenses above the AGI floor, the qualifying itemized total
  // (line 5), and 5% of what exceeds the standard deduction (line 9).
  Money itemized_medical;  // less the insurance subtracted on Schedule SB
  // Gifts to charity as the IRC Wisconsin adopts allows them (Schedule I
  // Part II line 1c; s. 71.01(6)(n): the IRC as amended to December 31,
  // 2022): cash within 50% of federal AGI (the 60% limit ran through 2025),
  // with no 0.5% floor; then Wisconsin's own carryovers, oldest first,
  // within what is left; the excess carries 5 years. Figured every year,
  // whether or not the credits are claimed, as the federal carryover is.
  Money gifts;                // the year's cash gifts
  Money gifts_limit;          // 50% of federal AGI
  Money gifts_over_limit;     // carried to the next 5 years
  Money gifts_carryover_in;   // Wisconsin's carryovers from earlier years
  Money gifts_carryover_used;
  Money gifts_carryover_expired;
  Money gifts_allowed;        // Schedule 1: the year's within the limit plus carryovers used
  // Mortgage interest under Wisconsin's limits (wi_mortgage_interest, or
  // else mortgage_interest).
  Money itemized_interest;
  std::vector<CharitableCarryover> gifts_carryover_next;  // to next year, oldest first
  // IRC 68 as Wisconsin adopts it (Wisconsin Tax Bulletin 234: the version
  // before P.L. 115-97). Over the applicable amount of federal AGI, the
  // limited deductions (state and local taxes, mortgage interest, gifts;
  // not medical expenses) lose the lesser of 3% of AGI over it or 80% of
  // them. Schedule 1's interest and gifts keep the share left, to 4 places
  // (DOR's 2026 Schedule I instructions, Worksheets B and C). The taxes are property tax and Wisconsin's tax
  // before credits; the 2022 IRC has no SALT limit from 2026.
  Money itemized_limitation_threshold;  // the applicable amount, when AGI is over it
  Money itemized_limited_deductions;    // what the limitation applies to
  Money itemized_limitation;            // the reduction of them
  std::optional<Decimal> itemized_limitation_share;  // the share left
  Money itemized_limited_away;          // interest and gifts it took off Schedule 1
  // AGI was over the applicable amount, but the household owes federal AMT,
  // so the limitation does not apply (DOR's 2026 Schedule I instructions,
  // Part II: not "if you are reporting alternative minimum tax on line 2 of
  // federal Schedule 2").
  bool itemized_limitation_waived = false;
  // Federal AMT is owed with the limitation, but would not be without it
  // (the lower Wisconsin tax, deducted federally, raises regular tax past
  // the minimum tax), so the limitation is kept. Set by household_taxes.
  bool itemized_limitation_waiver_undone = false;
  Money itemized_total;
  Money itemized_deduction_credit;
  Money school_property_tax_credit;  // line 17: renter's and homeowner's
  Money married_couple_credit;       // line 18: 3% of lesser-earning spouse's earned income up to $16,000 (max $480)
  Money credits;     // line 22: the credits, not more than the tax
  Money net_tax;     // line 23: net tax, after those credits (deducted federally as state income tax)
  // Homestead credit (Schedule H, Form 1 line 34): refundable, so it can
  // take the year below zero.
  Money homestead_household_income;  // Schedule H line 12c, when figured
  Money homestead_property_taxes;    // line 15: property taxes and rent constituting them
  Money homestead_credit;            // line 19
  Money tax;  // net tax less refundable credits: what the household pays (negative: a refund)
  // Claiming the 67+ subtraction bars every Wisconsin credit that year
  // (s. 71.05(6)(b)54m. d.). It is optional: the household claims it, or
  // the credits, whichever leaves less tax (ties: the subtraction).
  bool credits_barred = false;       // the subtraction was claimed
  Money credits_given_up;            // the credits it barred
  Money retirement_subtraction_declined;  // not claimed: the credits were worth more
  std::optional<Money> other_choice_tax;  // net tax the other way, when there was a choice
  bool roth_conversions_counted = false;  // the option in effect, when it mattered
};

// Wisconsin income tax for a full-year resident household, after federal
// AGI is known. Wisconsin income = federal AGI + federally tax-exempt
// interest Wisconsin taxes - taxable Social Security - U.S. government
// interest + the capital gain adjustment - the 67+ retirement subtraction.
// Wisconsin has no preferential rate on dividends. Then the sliding-scale
// standard deduction and exemptions, and the rate schedule.
//
// Capital gains and losses (Schedule WD, 2025 form and instructions): each
// holding period less Wisconsin's own carryover; a net gain loses 30% of
// the smaller of the net long-term gain and the net gain; a net loss is
// allowed up to the smallest of $3,000 ($1,500 married filing separately)
// and Wisconsin ordinary income (Wisconsin income without capital gains and
// losses, taken here as federal AGI less Form 1040 line 7 plus the other
// modifications; taxable Social Security is not refigured without the
// gains), and the rest carries over (Part V).
//
// Retirement subtraction (s. 71.05(6)(b)54m.): qualifying income is
// pensions_annuities (assumed to be from qualified plans), IRA
// distributions less QCDs, and, per options, Roth conversions. Limit:
// $48,000 on a joint return when both spouses are 67+ by year end; $24,000
// when one is (or for a single filer who is). Household income is pooled,
// not split by spouse: when only one spouse is 67+, the $24,000 is applied
// to the household's qualifying income, which overstates the subtraction
// if the younger spouse received it.
//
// Ages are attained on the birthday (Wisconsin has no day-before rule in
// these provisions).
//
// Credits, from HouseholdYear::expenses and wi_credit_inputs (rent),
// against the tax and not more than it:
// - Itemized deduction credit (s. 71.07(5), Schedule 1): 5% of medical
//   expenses above 7.5% of federal AGI, mortgage interest and gifts to
//   charity, less the Wisconsin standard deduction.
// - School property tax credit (s. 71.07(9), Form 1 line 17): 12% of
//   property taxes, or of rent constituting property taxes (20% of rent
//   with heat, 25% without), on at most $2,500 ($1,250 married filing
//   separately) in all. Figured as DOR's tables do: each amount falls in a
//   $25 (property taxes) or $100 (rent) step, and the credit is that of
//   the step's midpoint, rounded to the dollar.
// - Homestead credit (ss. 71.51-71.55, Schedule H), refundable: for a
//   household with someone 62 or older by year end (age attained the day
//   before the birthday) or with wages, and household income under
//   $24,680. Household income is Wisconsin income plus Social Security,
//   QCDs and Roth distributions, nontaxable interest, and the year's
//   capital gains with no losses or carryovers against them (Pub. 127: per
//   transaction, each holding period's net taken as one). Property taxes
//   plus 20% (heat included) or 25% of rent, up to $1,460, less Table A's
//   amount for the household income, and 80% of that by Table B (at least
//   $10). Figured as DOR's tables do.
// Claiming the 67+ subtraction gives up the credits; both ways are
// figured and the lower net tax is taken.
//
// Not modeled: for the homestead credit, disability (under 62 without
// wages), dependents, married filing separately, and the other income
// Schedule H counts (nontaxable pensions, support, public assistance);
// - Married couple credit (s. 71.07(6), Form 1 line 18): on a joint return
//   when both spouses have positive qualified earned income, 3% of the
//   lesser-earning spouse's earned income up to $16,000 (max $480),
//   nonrefundable.
// other credits (earned income and so on), the $5,000 subtraction for 65+ under $15,000/$30,000 AGI, the 60%
// exclusion for farm assets, federal/Wisconsin basis differences,
// dependents, part-year residency, other modifications. A married person
// filing as head of household (married, not filing jointly: $1,500 loss
// limit) is not distinguished: head of household gets $3,000.
// Wisconsin has no qualifying surviving spouse status: RulesError.
// `owes_federal_amt`: the household owes federal AMT this year, which
// waives the IRC 68 limitation. household_taxes figures it.
WisconsinTax wisconsin_household_tax(Rules wi_rules, const HouseholdYear& household, const HouseholdTax& federal,
                                     const WisconsinOptions& options = {}, bool owes_federal_amt = false);

// The sliding-scale standard deduction for a status and Wisconsin income.
Money wisconsin_standard_deduction(Rules wi_rules, FilingStatus status, Money wisconsin_income);

// The school property tax credit for a year's property taxes and rent, by
// DOR's tables, before the limit of the tax.
Money school_property_tax_credit(Rules wi_rules, FilingStatus status, Money property_tax, const WisconsinCreditInputs& rent);

// The married couple credit (s. 71.07(6), Form 1 line 18) before the limit
// of the tax: on a joint return when both spouses have positive qualified
// earned income, 3% of the lesser-earning spouse's earned income capped at
// $16,000 (max $480); $0 otherwise.
Money married_couple_credit(Rules wi_rules, FilingStatus status, Money primary_earned_income, Money spouse_earned_income);

// Homestead credit Table A: the amount for a household income (Schedule H
// line 17). Table B: the credit for line 18 (property taxes counted, up to
// $1,460, less line 17). homestead_credit: line 19 for a household income
// and property taxes plus rent constituting property taxes (line 15).
Money homestead_table_a(Rules wi_rules, Money household_income);
Money homestead_table_b(Rules wi_rules, Money line18);
Money homestead_credit(Rules wi_rules, Money household_income, Money property_taxes);

}  // namespace retiretier
