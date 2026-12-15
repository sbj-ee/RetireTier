#pragma once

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
  Money wisconsin_income;
  Money standard_deduction;  // sliding scale on Wisconsin income
  Money exemptions;          // $700 per person, + $250 per person 65+
  Money taxable_income;
  Money tax;  // before credits
  // Claiming the 67+ subtraction bars every Wisconsin credit that year
  // (s. 71.05(6)(b)54m. d.). No credits are modeled yet, so the subtraction
  // is always taken; this flag says the credits were given up.
  bool credits_barred = false;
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
// Not modeled: credits (itemized deduction, school property tax, etc.),
// the $5,000 subtraction for 65+ under $15,000/$30,000 AGI, the 60%
// exclusion for farm assets, federal/Wisconsin basis differences,
// dependents, part-year residency, other modifications. A married person
// filing as head of household (married, not filing jointly: $1,500 loss
// limit) is not distinguished: head of household gets $3,000.
// Wisconsin has no qualifying surviving spouse status: RulesError.
WisconsinTax wisconsin_household_tax(Rules wi_rules, const HouseholdYear& household, const HouseholdTax& federal,
                                     const WisconsinOptions& options = {});

// The sliding-scale standard deduction for a status and Wisconsin income.
Money wisconsin_standard_deduction(Rules wi_rules, FilingStatus status, Money wisconsin_income);

}  // namespace retiretier
