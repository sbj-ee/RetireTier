#include "retiretier/wisconsin_tax.hpp"

#include <stdexcept>
#include <string>

#include "retiretier/decimal.hpp"
#include "retiretier/federal_tax.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/int128.hpp"

namespace retiretier {
namespace {

Money money_at(const nlohmann::json& row, const char* key) { return Money::parse(row.at(key).get<std::string>()); }

// Age attained on the birthday: at least `age` by December 31 of `year`.
bool at_least_age_by_dec_31(const Date& birth, std::int64_t age, int year) {
  return birth.year + age <= year;
}

std::string wi_status_key(FilingStatus s) {
  if (s == FilingStatus::QualifyingSurvivingSpouse) {
    throw RulesError("Wisconsin has no qualifying surviving spouse status; file as single or head of household");
  }
  return status_key(s);
}

Money clamp_zero(Money m) { return m < Money{} ? Money{} : m; }

// part / whole (whole > 0) as a decimal carried to `places` places, rounded
// half up.
Decimal share(Money part, Money whole, int places) {
  detail::i128 scale = 1;
  for (int i = 0; i < places; ++i) scale *= 10;
  return Decimal::from_units(detail::to_i64(detail::round_div(static_cast<detail::i128>(part.cents()) * scale,
                                                              static_cast<detail::i128>(whole.cents()))),
                             places);
}

// a * b / c in whole dollars (cents in, cents out), rounded half up; c > 0.
Money dollars_of(std::int64_t a_cents, std::int64_t b_cents, std::int64_t c_cents) {
  const detail::i128 num = static_cast<detail::i128>(a_cents) * b_cents;
  return Money::dollars(detail::to_i64(detail::round_div(num, static_cast<detail::i128>(c_cents) * 100)));
}

}  // namespace

Money homestead_table_a(Rules rules, Money household_income) {
  const Money threshold = rules.money("wi.homestead_credit.income_threshold");
  const Money most = rules.money("wi.homestead_credit.max_household_income");
  const Money taxes = rules.money("wi.homestead_credit.max_property_tax");
  if (household_income < threshold) return Money{};
  if (household_income >= most) return taxes;
  // The step the income is in (the last one ends at the maximum), and the
  // reduction at its midpoint. DOR's rate is taxes / (most - threshold),
  // which the statute rounds to 8.785%: the credit ends exactly at `most`.
  const std::int64_t step = rules.money("wi.homestead_credit.table_step_income").cents();
  const std::int64_t low = threshold.cents() + (household_income - threshold).cents() / step * step;
  const std::int64_t high = std::min(low + step, most.cents());
  const std::int64_t mid_over_twice = (low + high) - 2 * threshold.cents();  // 2 x (midpoint - threshold)
  return dollars_of(taxes.cents(), mid_over_twice, 2 * (most - threshold).cents());
}

Money homestead_table_b(Rules rules, Money line18) {
  const Money taxes = rules.money("wi.homestead_credit.max_property_tax");
  const Decimal rate = rules.decimal("wi.homestead_credit.rate");
  if (line18 <= Money{}) return Money{};
  if (line18 >= taxes) return multiply(taxes, rate).round_to_dollar();
  const std::int64_t step = rules.money("wi.homestead_credit.table_step_credit").cents();
  const Money mid = Money::from_cents(line18.cents() / step * step + step / 2);
  return max(multiply(mid, rate).round_to_dollar(), rules.money("wi.homestead_credit.minimum"));
}

Money homestead_credit(Rules rules, Money household_income, Money property_taxes) {
  if (household_income >= rules.money("wi.homestead_credit.max_household_income")) return Money{};
  const Money line16 = min(property_taxes, rules.money("wi.homestead_credit.max_property_tax"));
  const Money line18 = clamp_zero(line16 - homestead_table_a(rules, household_income));
  return homestead_table_b(rules, line18);
}

Money wisconsin_standard_deduction(Rules rules, FilingStatus status, Money income) {
  const auto& table = rules.table("wi.standard_deduction." + wi_status_key(status));
  if (!table.is_array() || table.empty()) throw RulesError("wi.standard_deduction table is empty");
  // The row whose "over" the income exceeds (the first row covers 0 and below).
  const nlohmann::json* row = &table.at(0);
  for (const auto& r : table) {
    if (money_at(r, "over") < income) row = &r;
  }
  const Money base = money_at(*row, "base");
  const Decimal rate = Decimal::parse(row->at("rate").get<std::string>());
  const Money excess = clamp_zero(income - money_at(*row, "minus_over"));
  const Money amount = clamp_zero(base - multiply(excess, rate));
  return amount < base ? amount : base;
}

Money married_couple_credit(Rules rules, FilingStatus status, Money primary_earned_income, Money spouse_earned_income) {
  if (status != FilingStatus::MarriedJoint) return Money{};
  const Money lesser = min(primary_earned_income, spouse_earned_income);
  if (lesser <= Money{}) return Money{};
  const Money cap = rules.money("wi.married_couple_credit.max_earned_income");
  const Decimal rate = rules.decimal("wi.married_couple_credit.rate");
  return multiply(min(lesser, cap), rate);
}

Money school_property_tax_credit(Rules rules, FilingStatus status, Money property_tax, const WisconsinCreditInputs& in) {
  const Money zero;
  const Decimal rate = rules.decimal("wi.school_property_tax_credit.rate");
  const Money most = multiply(rules.money(status == FilingStatus::MarriedSeparate
                                              ? "wi.school_property_tax_credit.max_property_tax_married_separate"
                                              : "wi.school_property_tax_credit.max_property_tax"),
                              rate);
  // DOR's tables: the credit for the midpoint of the step the amount is in.
  const auto table = [&](Money amount, Money step, const Decimal* share) {
    if (amount <= zero) return zero;
    const Money low = Money::from_cents(amount.cents() / step.cents() * step.cents());
    const Money mid = low + Money::from_cents(step.cents() / 2);
    const Money taxes = share ? multiply(mid, *share) : mid;
    return min(multiply(taxes, rate).round_to_dollar(), most);
  };
  const Money rent_step = rules.money("wi.school_property_tax_credit.table_step_rent");
  const Decimal with_heat = rules.decimal("wi.school_property_tax_credit.rent_share_heat_included");
  const Decimal without_heat = rules.decimal("wi.school_property_tax_credit.rent_share_heat_not_included");
  const Money renter = min(table(in.rent_heat_included, rent_step, &with_heat) +
                               table(in.rent_heat_not_included, rent_step, &without_heat),
                           most);
  const Money homeowner =
      table(property_tax, rules.money("wi.school_property_tax_credit.table_step_property_tax"), nullptr);
  return min(renter + homeowner, most);
}

namespace {

// One way of filing: with the 67+ subtraction (and no credits) or without it.
WisconsinTax figure(Rules rules, const HouseholdYear& h, const HouseholdTax& federal, const WisconsinOptions& options,
                    bool claim_subtraction, bool owes_federal_amt) {
  const HouseholdIncome& in = h.income;
  const bool joint = h.filing.status == FilingStatus::MarriedJoint;
  WisconsinTax out;
  out.federal_agi = federal.agi;

  // Additions: federally tax-exempt interest, except bonds Wisconsin also exempts.
  out.addition_state_municipal_interest = in.tax_exempt_interest - in.tax_exempt_interest_wi_exempt;

  // Subtractions.
  out.subtraction_social_security = federal.taxable_social_security;
  out.subtraction_us_government_interest = in.us_government_interest;

  const std::int64_t age67 = rules.integer("wi.retirement_subtraction.age");
  const bool primary67 = at_least_age_by_dec_31(h.primary.birth, age67, h.tax_year);
  const bool spouse67 = joint && h.spouse && at_least_age_by_dec_31(h.spouse->birth, age67, h.tax_year);
  if (joint && primary67 && spouse67) {
    out.retirement_subtraction_limit = rules.money("wi.retirement_subtraction.joint_limit");
  } else if (primary67 || spouse67) {
    out.retirement_subtraction_limit = rules.money("wi.retirement_subtraction.individual_limit");
  }
  out.qualifying_retirement_income =
      in.pensions_annuities + (in.ira_distributions - in.qualified_charitable_distributions);
  if (options.roth_conversions_qualify_for_retirement_subtraction) {
    out.qualifying_retirement_income += in.roth_conversions;
  }
  if (claim_subtraction) {
    out.subtraction_retirement = min(out.qualifying_retirement_income, out.retirement_subtraction_limit);
  }
  out.credits_barred = out.subtraction_retirement > Money{};
  out.roth_conversions_counted = claim_subtraction && options.roth_conversions_qualify_for_retirement_subtraction &&
                                 in.roth_conversions > Money{} && out.retirement_subtraction_limit > Money{};

  // Schedule WD, with Wisconsin's own carryovers. Its loss limit depends on
  // ordinary income after the Schedule SB subtractions, so it is figured
  // again once the medical care insurance subtraction is known.
  const Money zero;
  const auto schedule_wd = [&] {
    out.wd_net_short_term = in.short_term_capital_gains - in.wi_capital_loss_carryover_short;  // line 8
    out.wd_net_long_term = in.long_term_capital_gains - in.wi_capital_loss_carryover_long;     // line 17
    out.wd_net_gain_or_loss = out.wd_net_short_term + out.wd_net_long_term;                   // line 18
    out.subtraction_capital_gain = zero;
    out.capital_loss_carryover_short_next = zero;
    out.capital_loss_carryover_long_next = zero;
    out.ordinary_income = federal.agi - federal.capital_gain_or_loss + out.addition_state_municipal_interest -
                          out.subtraction_social_security - out.subtraction_us_government_interest -
                          out.subtraction_retirement - out.subtraction_medical_care_insurance;
    if (out.wd_net_gain_or_loss >= zero) {
      const Money line19 = out.wd_net_long_term > zero ? min(out.wd_net_long_term, out.wd_net_gain_or_loss) : zero;
      if (line19 > zero) {
        out.subtraction_capital_gain = multiply(line19, rules.decimal("wi.capital_gain_exclusion.rate"));  // line 20
      }
      out.capital_gain_or_loss = out.wd_net_gain_or_loss - out.subtraction_capital_gain;  // line 27
    } else {
      // Line 28: the smallest of the loss, the limit, and ordinary income (0 if that is a loss).
      const Money limit = rules.money(h.filing.status == FilingStatus::MarriedSeparate
                                          ? "wi.capital_loss_limit.married_separate"
                                          : "wi.capital_loss_limit.other");
      const Money line28 = min(min(-out.wd_net_gain_or_loss, limit), clamp_zero(out.ordinary_income));
      out.capital_gain_or_loss = -line28;
      // Part V.
      const Money line30 = clamp_zero(-out.wd_net_short_term);
      Money line33;
      if (line30 > zero) {
        const Money line32 = line30 - clamp_zero(out.wd_net_long_term);
        line33 = min(line28, line32);
        out.capital_loss_carryover_short_next = clamp_zero(line32 - line33);  // line 34
      }
      const Money line35 = clamp_zero(-out.wd_net_long_term);
      if (line35 > zero) {
        const Money line37 = line35 - clamp_zero(out.wd_net_short_term);
        const Money line38 = line28 - line33;
        out.capital_loss_carryover_long_next = clamp_zero(line37 - line38);  // line 39
      }
    }
    out.capital_gain_adjustment = out.capital_gain_or_loss - federal.capital_gain_or_loss;
    out.wisconsin_income = out.ordinary_income + out.capital_gain_or_loss;
  };
  schedule_wd();

  // Medical care insurance (s. 71.05(6)(b)35., 38. and 42.; Schedule SB
  // line 6): premiums paid after the premium tax credit, up to Wisconsin
  // income without this subtraction (worksheet line 9). The plan treats
  // the advance credit as the credit allowed, so worksheet lines 4 and 7
  // leave the premiums paid after it.
  if (h.expenses.medical_insurance > zero) {
    const Money paid = multiply(h.expenses.medical_insurance, rules.decimal("wi.medical_care_insurance_subtraction.rate"));
    out.subtraction_medical_care_insurance = min(paid, clamp_zero(out.wisconsin_income));
    if (out.subtraction_medical_care_insurance > zero) schedule_wd();
  }

  // Standard deduction and exemptions.
  out.standard_deduction = wisconsin_standard_deduction(rules, h.filing.status, clamp_zero(out.wisconsin_income));
  const Money personal = rules.money("wi.exemption.personal");
  const Money age65 = rules.money("wi.exemption.age_65");
  const int people = joint ? 2 : 1;
  int over65 = at_least_age_by_dec_31(h.primary.birth, 65, h.tax_year) ? 1 : 0;
  if (joint && h.spouse && at_least_age_by_dec_31(h.spouse->birth, 65, h.tax_year)) ++over65;
  out.exemptions = personal * people + age65 * over65;

  out.taxable_income = clamp_zero(out.wisconsin_income - out.standard_deduction - out.exemptions);
  out.tax_before_credits = income_tax(rules, h.filing.status, out.taxable_income);

  // Gifts under the IRC as Wisconsin adopts it (Schedule I line 1c), for
  // Schedule 1: figured even when the credits are barred, since the
  // carryovers are used up either way (Reg. 1.170A-10(b)(2)).
  {
    const DeductibleExpenses& c = h.expenses;
    out.gifts = c.charitable_gifts;
    if (out.gifts > zero || !c.wi_charitable_carryover.empty()) {
      out.gifts_limit = multiply(clamp_zero(out.federal_agi), rules.decimal("wi.charitable.cash_agi_limit"));
      const GiftLimit g = gifts_within_limit(out.gifts, c.wi_charitable_carryover, out.gifts_limit, h.tax_year,
                                             static_cast<int>(rules.integer("wi.charitable.carryover_years")),
                                             "wi_charitable_carryover");
      out.gifts_over_limit = g.over_limit;
      out.gifts_carryover_in = g.carryover_in;
      out.gifts_carryover_used = g.carryover_used;
      out.gifts_carryover_expired = g.carryover_expired;
      out.gifts_allowed = g.allowed + g.carryover_used;
      out.gifts_carryover_next = g.carryover_next;
      if (g.over_limit > zero) out.gifts_carryover_next.push_back({h.tax_year, g.over_limit});
    }
  }

  out.itemized_interest = h.expenses.wi_mortgage_interest.value_or(h.expenses.mortgage_interest);

  if (!out.credits_barred) {
    const DeductibleExpenses& c = h.expenses;
    // Schedule 1, with medical expenses above the federal AGI floor (Form 1
    // line 3). State income and property taxes are not on Schedule 1.
    out.itemized_medical = clamp_zero(
        c.medical_expenses - multiply(out.federal_agi, rules.decimal("wi.itemized_deduction_credit.medical_agi_floor")));
    // Medical care insurance subtracted on Schedule SB is not also a
    // medical expense here (Form 1 instructions, line 13 worksheet): the
    // deductible medical (line 4) is split by insurance's share of all
    // medical expenses (line 3, to 4 places), and the insurance part is
    // reduced by the subtraction (lines 5, 10-12, 15).
    if (out.subtraction_medical_care_insurance > zero && out.itemized_medical > zero) {
      const auto places = static_cast<int>(rules.integer("wi.itemized_deduction_credit.insurance_ratio_places"));
      const Decimal ratio = share(c.medical_insurance, c.medical_expenses, places);
      const Money insurance_part = multiply(out.itemized_medical, ratio);                        // line 5
      out.itemized_medical = (out.itemized_medical - insurance_part) +                          // line 10
                             clamp_zero(insurance_part - out.subtraction_medical_care_insurance);  // line 12
    }
    Money interest = out.itemized_interest;
    Money gifts = out.gifts_allowed;
    const Money threshold = rules.money("wi.itemized_limitation.applicable_amount." + wi_status_key(h.filing.status));
    if (out.federal_agi > threshold && owes_federal_amt) {
      out.itemized_limitation_waived = true;
    } else if (out.federal_agi > threshold) {
      out.itemized_limitation_threshold = threshold;
      out.itemized_limited_deductions = c.property_tax + out.tax_before_credits + interest + gifts;
      if (out.itemized_limited_deductions > zero) {
        out.itemized_limitation =
            min(multiply(out.federal_agi - threshold, rules.decimal("wi.itemized_limitation.rate")),
                multiply(out.itemized_limited_deductions, rules.decimal("wi.itemized_limitation.max_share")));
        const Decimal left = share(out.itemized_limited_deductions - out.itemized_limitation,
                                   out.itemized_limited_deductions,
                                   static_cast<int>(rules.integer("wi.itemized_limitation.ratio_places")));
        out.itemized_limitation_share = left;
        interest = multiply(interest, left);
        gifts = multiply(gifts, left);
        out.itemized_limited_away = (out.itemized_interest + out.gifts_allowed) - (interest + gifts);
      }
    }
    out.itemized_total = out.itemized_medical + interest + gifts;
    out.itemized_deduction_credit = multiply(clamp_zero(out.itemized_total - out.standard_deduction),
                                             rules.decimal("wi.itemized_deduction_credit.rate"));
    out.school_property_tax_credit = school_property_tax_credit(rules, h.filing.status, c.property_tax, h.wi_credit_inputs);
    out.married_couple_credit = married_couple_credit(rules, h.filing.status,
                                                      h.wi_credit_inputs.primary_earned_income,
                                                      h.wi_credit_inputs.spouse_earned_income);
    out.credits = min(out.itemized_deduction_credit + out.school_property_tax_credit + out.married_couple_credit,
                      out.tax_before_credits);
  }
  out.net_tax = out.tax_before_credits - out.credits;

  // Homestead credit (Schedule H), barred too by the 67+ subtraction (Step 2h).
  const FilingStatus st = h.filing.status;
  if (!out.credits_barred && (st == FilingStatus::Single || st == FilingStatus::HeadOfHousehold || joint)) {
    const int age = static_cast<int>(rules.integer("wi.homestead_credit.age"));
    const bool qualifies = attained_age_by_year_end(h.primary.birth, age, h.tax_year) ||
                           (joint && h.spouse && attained_age_by_year_end(h.spouse->birth, age, h.tax_year)) ||
                           in.wages > zero;
    const WisconsinCreditInputs& rent = h.wi_credit_inputs;
    const Money taxes =
        h.expenses.property_tax +
        multiply(rent.rent_heat_included, rules.decimal("wi.homestead_credit.rent_share_heat_included")) +
        multiply(rent.rent_heat_not_included, rules.decimal("wi.homestead_credit.rent_share_heat_not_included"));
    if (qualifies && taxes > zero) {
      out.homestead_property_taxes = taxes;
      // Lines 7-12: Wisconsin income, then what it leaves out. Capital gains
      // count in full and losses not at all (the exclusion, line 11d;
      // carryovers used, 11e; current losses deducted, 11j).
      out.homestead_household_income =
          out.wisconsin_income + in.social_security_benefits + in.qualified_charitable_distributions +
          in.roth_distributions + in.us_government_interest + in.tax_exempt_interest_wi_exempt -
          out.capital_gain_or_loss + clamp_zero(in.short_term_capital_gains) + clamp_zero(in.long_term_capital_gains);
      out.homestead_credit = homestead_credit(rules, out.homestead_household_income, taxes);
    }
  }
  out.tax = out.net_tax - out.homestead_credit;
  return out;
}

}  // namespace

WisconsinTax wisconsin_household_tax(Rules rules, const HouseholdYear& h, const HouseholdTax& federal,
                                     const WisconsinOptions& options, bool owes_federal_amt) {
  if (rules.jurisdiction() != "us-wi") {
    throw RulesError("wisconsin_household_tax needs us-wi rules, not " + rules.jurisdiction());
  }
  if (rules.tax_year() != h.tax_year) {
    throw RulesError("Wisconsin rules are for " + std::to_string(rules.tax_year()) + " but the household year is " +
                     std::to_string(h.tax_year));
  }
  validate_household(h);
  (void)wi_status_key(h.filing.status);  // no qualifying surviving spouse status in Wisconsin
  WisconsinTax with = figure(rules, h, federal, options, true, owes_federal_amt);
  if (!with.credits_barred) return with;  // nothing to choose: the credits apply
  // The credits are only worth a look when there are some to claim.
  const DeductibleExpenses& c = h.expenses;
  const bool any_credit_inputs = h.wi_credit_inputs.any() || c.property_tax > Money{} || c.medical_expenses > Money{} ||
                                 c.mortgage_interest > Money{} || c.charitable_gifts > Money{} ||
                                 c.wi_mortgage_interest.value_or(Money{}) > Money{} ||
                                 c.wi_charitable_carryover_total() > Money{};
  if (!any_credit_inputs) return with;
  WisconsinTax without = figure(rules, h, federal, options, false, owes_federal_amt);
  with.credits_given_up = without.credits + without.homestead_credit;
  if (without.tax < with.tax) {
    without.retirement_subtraction_declined = with.subtraction_retirement;
    without.other_choice_tax = with.tax;
    return without;
  }
  with.other_choice_tax = without.tax;
  return with;
}

}  // namespace retiretier
