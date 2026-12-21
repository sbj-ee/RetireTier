#include "retiretier/household_tax.hpp"

#include <stdexcept>
#include <string>

#include "retiretier/federal_tax.hpp"
#include "retiretier/senior_deduction.hpp"
#include "retiretier/social_security_tax.hpp"

namespace retiretier {
namespace {

void require_non_negative(const char* name, Money m) {
  if (m < Money{}) throw std::invalid_argument(std::string(name) + " must not be negative (got " + m.to_string() + ")");
}

}  // namespace

void validate_household(const HouseholdYear& h) {
  const HouseholdIncome& in = h.income;
  require_non_negative("wages", in.wages);
  require_non_negative("taxable_interest", in.taxable_interest);
  require_non_negative("tax_exempt_interest", in.tax_exempt_interest);
  require_non_negative("pensions_annuities", in.pensions_annuities);
  require_non_negative("ira_distributions", in.ira_distributions);
  require_non_negative("qualified_charitable_distributions", in.qualified_charitable_distributions);
  require_non_negative("roth_conversions", in.roth_conversions);
  require_non_negative("roth_distributions", in.roth_distributions);
  require_non_negative("other_ordinary_income", in.other_ordinary_income);
  require_non_negative("social_security_benefits", in.social_security_benefits);
  require_non_negative("adjustments", in.adjustments);
  require_non_negative("ordinary_dividends", in.ordinary_dividends);
  require_non_negative("qualified_dividends", in.qualified_dividends);
  require_non_negative("capital_loss_carryover_short", in.capital_loss_carryover_short);
  require_non_negative("capital_loss_carryover_long", in.capital_loss_carryover_long);
  require_non_negative("wi_capital_loss_carryover_short", in.wi_capital_loss_carryover_short);
  require_non_negative("wi_capital_loss_carryover_long", in.wi_capital_loss_carryover_long);
  if (in.ordinary_dividends < in.qualified_dividends) {
    throw std::invalid_argument("qualified_dividends is part of ordinary_dividends and cannot exceed it");
  }
  require_non_negative("us_government_interest", in.us_government_interest);
  require_non_negative("tax_exempt_interest_wi_exempt", in.tax_exempt_interest_wi_exempt);
  if (in.taxable_interest < in.us_government_interest) {
    throw std::invalid_argument("us_government_interest is part of taxable_interest and cannot exceed it");
  }
  if (in.tax_exempt_interest < in.tax_exempt_interest_wi_exempt) {
    throw std::invalid_argument("tax_exempt_interest_wi_exempt is part of tax_exempt_interest and cannot exceed it");
  }
  if (h.income.ira_distributions < h.income.qualified_charitable_distributions) {
    throw std::invalid_argument("qualified_charitable_distributions cannot exceed ira_distributions");
  }
  if (h.itemized_deductions) require_non_negative("itemized_deductions", *h.itemized_deductions);
  const DeductibleExpenses& ex = h.expenses;
  require_non_negative("medical_expenses", ex.medical_expenses);
  require_non_negative("medical_insurance", ex.medical_insurance);
  if (ex.medical_insurance > ex.medical_expenses) {
    throw std::invalid_argument("medical_insurance is part of medical_expenses, so cannot be more than it");
  }
  require_non_negative("state_income_tax", ex.state_income_tax);
  require_non_negative("property_tax", ex.property_tax);
  require_non_negative("mortgage_interest", ex.mortgage_interest);
  if (ex.wi_mortgage_interest) require_non_negative("wi_mortgage_interest", *ex.wi_mortgage_interest);
  require_non_negative("charitable_gifts", ex.charitable_gifts);
  const auto check_carryover = [&](const std::vector<CharitableCarryover>& carryover, const std::string& what) {
    int last = 0;
    for (const auto& c : carryover) {
      require_non_negative(what.c_str(), c.amount);
      if (c.year >= h.tax_year) {
        throw std::invalid_argument(what + ": " + std::to_string(c.year) + " is not before " +
                                    std::to_string(h.tax_year));
      }
      if (c.year <= last) throw std::invalid_argument(what + ": give each year once, oldest first");
      last = c.year;
    }
  };
  check_carryover(ex.charitable_carryover, "charitable_carryover");
  check_carryover(ex.wi_charitable_carryover, "wi_charitable_carryover");
  // Wisconsin's own interest and carryover are expenses too: with a given
  // total, Schedule 1 would add them to it.
  if (h.itemized_deductions &&
      (ex.any() || ex.wi_mortgage_interest || ex.wi_charitable_carryover_total() > Money{})) {
    throw std::invalid_argument("give itemized_deductions or the expenses Schedule A is figured from, not both");
  }
  require_non_negative("rent_heat_included", h.wi_credit_inputs.rent_heat_included);
  require_non_negative("rent_heat_not_included", h.wi_credit_inputs.rent_heat_not_included);
  require_non_negative("primary_earned_income", h.wi_credit_inputs.primary_earned_income);
  require_non_negative("spouse_earned_income", h.wi_credit_inputs.spouse_earned_income);
  const bool joint = h.filing.status == FilingStatus::MarriedJoint;
  if (joint && !h.spouse) throw std::invalid_argument("a joint return needs the spouse");
  if (!joint && h.spouse) {
    throw std::invalid_argument("only a joint return takes a spouse (status is " + status_key(h.filing.status) + ")");
  }
  (void)threshold_column(h.filing);  // validates lived_with_spouse
}

namespace {

// 65+ and blind boxes on Form 1040: the filer's own, plus the spouse's on
// a joint return.
int aged_or_blind_boxes(const HouseholdYear& h) {
  const auto boxes = [&](const Filer& f) {
    return (attained_age_by_year_end(f.birth, 65, h.tax_year) ? 1 : 0) + (f.blind ? 1 : 0);
  };
  return boxes(h.primary) + (h.spouse ? boxes(*h.spouse) : 0);
}

std::string niit_threshold_id(FilingStatus s) {
  switch (s) {
    case FilingStatus::MarriedJoint:
    case FilingStatus::QualifyingSurvivingSpouse:
      return "niit.threshold.joint";
    case FilingStatus::MarriedSeparate:
      return "niit.threshold.mfs";
    default:
      return "niit.threshold.other";
  }
}

// Qualified Dividends and Capital Gain Tax Worksheet (2025 Form 1040
// instructions, line 16), with exact schedule tax in place of the Tax
// Table. Line numbers in comments. With no preferential income it reduces
// to the rate schedule on all of taxable income, and no gains rules are read.
void apply_capital_gain_worksheet(Rules rules, FilingStatus status, const HouseholdIncome& in, HouseholdTax& out) {
  const Money line1 = out.taxable_income;
  // Line 3: the smaller of Schedule D lines 15 and 16, if both are gains.
  const Money line3 = out.net_long_term > Money{} && out.net_capital_gain_or_loss > Money{}
                          ? min(out.net_long_term, out.net_capital_gain_or_loss)
                          : Money{};
  const Money line4 = in.qualified_dividends + line3;
  const Money line5 = max(line1 - line4, Money{});
  out.ordinary_taxable_income = line5;
  if (line4 == Money{}) {
    out.federal_income_tax = income_tax(rules, status, line1);
    return;
  }
  const std::string key = federal_status_key(status);
  const Money line6 = rules.money("fed.capital_gains.zero_rate_max." + key);
  const Money line7 = min(line1, line6);
  const Money line8 = min(line5, line7);
  const Money line9 = line7 - line8;  // taxed at 0%
  const Money line10 = min(line1, line4);
  const Money line12 = line10 - line9;
  const Money line13 = rules.money("fed.capital_gains.fifteen_rate_max." + key);
  const Money line14 = min(line1, line13);
  const Money line15 = line5 + line9;
  const Money line16 = max(line14 - line15, Money{});
  const Money line17 = min(line12, line16);  // taxed at 15%
  const Money line18 = multiply(line17, rules.decimal("fed.capital_gains.rate_15"));
  const Money line19 = line9 + line17;
  const Money line20 = line10 - line19;  // taxed at 20%
  const Money line21 = multiply(line20, rules.decimal("fed.capital_gains.rate_20"));
  const Money line22 = income_tax(rules, status, line5);
  const Money line23 = line18 + line21 + line22;
  const Money line24 = income_tax(rules, status, line1);
  out.preferential_income = line10;
  out.taxed_at_0 = line9;
  out.taxed_at_15 = line17;
  out.taxed_at_20 = line20;
  out.federal_income_tax = min(line23, line24);
}

// The 26% and 28% rates of IRC 55(b)(1)(A) on an amount (Form 6251 line 7,
// Part III lines 18 and 39: the form's "multiply by 28% and subtract" is the
// same tax).
Money amt_rate_tax(Rules rules, Money amount, Money rate_break) {
  const Decimal low = rules.decimal("fed.amt.rate_low");
  if (amount <= rate_break) return multiply(amount, low);
  return multiply(rate_break, low) + multiply(amount - rate_break, rules.decimal("fed.amt.rate_high"));
}

// Form 6251 (2025 form and instructions; IRC 55-56), after regular tax.
// `taxable_before_floor` is Form 1040 line 15 as it would be if it could be
// negative. Nothing is figured for years whose rules have no AMT amounts.
void apply_amt(Rules rules, const HouseholdYear& h, Money taxable_before_floor, HouseholdTax& out) {
  if (!rules.has("fed.amt.exemption.joint")) return;
  const Money zero;
  AlternativeMinimumTax& a = out.amt;
  const FilingStatus status = h.filing.status;
  const bool joint = status == FilingStatus::MarriedJoint || status == FilingStatus::QualifyingSurvivingSpouse;
  const bool separate = status == FilingStatus::MarriedSeparate;

  // Part I. Line 1b: AGI less Form 1040 line 14 without the senior
  // deduction, which is treated as a personal exemption and added back.
  a.income_before_adjustments = taxable_before_floor + out.senior_deduction;
  if (out.itemized) {
    if (out.schedule_a) {
      a.taxes_or_standard_deduction = out.schedule_a->taxes_deducted;  // line 2a: Schedule A line 7
      a.overall_limitation = out.schedule_a->overall_limitation;      // IRC 56(b)(1)(E)
    }
  } else {
    a.taxes_or_standard_deduction = out.deduction;  // line 2a: Form 1040 line 12e
  }
  Money amti = a.income_before_adjustments + a.taxes_or_standard_deduction - a.overall_limitation;

  // Part II. The exemption, less the phase-out rate on AMT income over the
  // threshold (IRC 55(d)). Married filing separately gets half the joint
  // exemption and adds to AMT income the same rate on the excess over where
  // the exemption is gone, up to the exemption (line 4 instructions).
  const Decimal rate = rules.decimal("fed.amt.phaseout_rate");
  const Money joint_exemption = rules.money("fed.amt.exemption.joint");
  const Money exemption = joint      ? joint_exemption
                          : separate ? divide(joint_exemption, Decimal::from_int(2))
                                     : rules.money("fed.amt.exemption.unmarried");
  const Money threshold = rules.money(joint ? "fed.amt.phaseout_threshold.joint" : "fed.amt.phaseout_threshold.other");
  if (separate) {
    const Money exemption_gone = threshold + divide(exemption, rate);
    if (amti > exemption_gone) a.separate_return_addition = min(multiply(amti - exemption_gone, rate), exemption);
    amti += a.separate_return_addition;
  }
  a.amti = amti;
  a.exemption = max(exemption - multiply(max(amti - threshold, zero), rate), zero);
  a.taxable_excess = max(amti - a.exemption, zero);  // line 6
  const Money rate_break = separate ? divide(rules.money("fed.amt.rate_break"), Decimal::from_int(2))
                                    : rules.money("fed.amt.rate_break");

  // Line 7. With qualified dividends or a net capital gain, Part III: they
  // keep their regular 0/15/20% rates (IRC 55(b)(3)), with the regular
  // tax's breakpoints, and the rest is taxed at 26/28%.
  const Money gain = out.net_long_term > zero && out.net_capital_gain_or_loss > zero
                         ? min(out.net_long_term, out.net_capital_gain_or_loss)
                         : zero;
  const Money line13 = h.income.qualified_dividends + gain;  // Qualified Dividends and Capital Gain Tax Worksheet line 4
  const Money line12 = a.taxable_excess;
  if (line12 == zero) {
    a.tentative_minimum_tax = zero;
  } else if (line13 == zero) {
    a.tentative_minimum_tax = amt_rate_tax(rules, line12, rate_break);
  } else {
    const std::string key = federal_status_key(status);
    const Money line16 = min(line12, line13);  // line 15 is line 13: no 25%/28% gain is modeled
    const Money line17 = line12 - line16;
    const Money line18 = amt_rate_tax(rules, line17, rate_break);
    const Money line19 = rules.money("fed.capital_gains.zero_rate_max." + key);
    const Money line20 = out.ordinary_taxable_income;  // the worksheet's line 5
    const Money line21 = max(line19 - line20, zero);
    const Money line22 = min(line12, line13);
    const Money line23 = min(line21, line22);  // taxed at 0%
    const Money line24 = line22 - line23;
    const Money line25 = rules.money("fed.capital_gains.fifteen_rate_max." + key);
    const Money line28 = line21 + line20;
    const Money line29 = max(line25 - line28, zero);
    const Money line30 = min(line24, line29);  // taxed at 15%
    const Money line31 = multiply(line30, rules.decimal("fed.capital_gains.rate_15"));
    const Money line33 = line22 - (line23 + line30);  // taxed at 20%
    const Money line34 = multiply(line33, rules.decimal("fed.capital_gains.rate_20"));
    const Money line38 = line18 + line31 + line34;
    const Money line39 = amt_rate_tax(rules, line12, rate_break);
    a.tentative_minimum_tax = min(line38, line39);  // line 40
  }
  a.regular_tax = out.federal_income_tax;
  a.amt = max(a.tentative_minimum_tax - a.regular_tax, zero);
}

// Capital Loss Carryover Worksheet (Schedule D instructions), lines 1-13,
// computed for this year's return: what carries to next year.
// `taxable_before_floor` is Form 1040 line 15 as it would be if it could be
// negative.
void carryovers(Money taxable_before_floor, HouseholdTax& out) {
  if (out.net_capital_gain_or_loss >= Money{}) return;
  const Money zero;
  const Money line2 = -out.capital_gain_or_loss;
  const Money line3 = max(taxable_before_floor + line2, zero);
  const Money line4 = min(line2, line3);
  const Money line5 = max(-out.net_short_term, zero);
  if (line5 > zero) {
    const Money line6 = max(out.net_long_term, zero);
    out.capital_loss_carryover_short_next = max(line5 - (line4 + line6), zero);  // line 8
  }
  const Money line9 = max(-out.net_long_term, zero);
  if (line9 > zero) {
    const Money line10 = max(out.net_short_term, zero);
    const Money line11 = max(line4 - line5, zero);
    out.capital_loss_carryover_long_next = max(line9 - (line10 + line11), zero);  // line 13
  }
}

}  // namespace

GiftLimit gifts_within_limit(Money gifts, const std::vector<CharitableCarryover>& carryover, Money limit, int tax_year,
                             int carryover_years, const std::string& what) {
  GiftLimit g;
  g.allowed = min(gifts, limit);
  g.over_limit = gifts - g.allowed;
  Money room = max(limit - gifts, Money{});
  for (const CharitableCarryover& c : carryover) {
    if (c.year < tax_year - carryover_years) {
      throw std::invalid_argument(what + ": " + std::to_string(c.year) + " has expired by " + std::to_string(tax_year));
    }
    g.carryover_in += c.amount;
    const Money used = min(c.amount, room);
    room -= used;
    g.carryover_used += used;
    const Money left = c.amount - used;
    if (left == Money{}) continue;
    if (c.year == tax_year - carryover_years) {
      g.carryover_expired += left;
    } else {
      g.carryover_next.push_back({c.year, left});
    }
  }
  return g;
}

ScheduleA figure_schedule_a(Rules rules, const HouseholdYear& h, Money agi, Money senior) {
  const DeductibleExpenses& ex = h.expenses;
  const bool mfs = h.filing.status == FilingStatus::MarriedSeparate;
  const Money base = max(agi, Money{});  // the AGI percentages of a negative AGI are zero
  ScheduleA a;

  // Lines 1-4: medical and dental expenses over 7.5% of AGI (IRC 213(a)).
  a.medical_expenses = ex.medical_expenses;
  a.medical_floor = multiply(base, rules.decimal("fed.medical.agi_floor"));
  a.medical = max(a.medical_expenses - a.medical_floor, Money{});

  // Lines 5-7: state and local taxes within the limit (IRC 164(b)(6)-(7)).
  // Through 2029 the limit is reduced by 30% of MAGI (AGI here: no foreign
  // exclusions) over the threshold, not below the minimum; from 2030 it is
  // the minimum. Married filing separately gets half. Figured only when
  // there are taxes (the limit is zero otherwise), as are the gift limits.
  a.taxes = ex.state_income_tax + ex.property_tax;
  if (a.taxes > Money{}) {
    const Money minimum = rules.money("fed.salt.minimum");
    Money limit = minimum;
    const bool limit_expired = !rules.has("fed.salt.limit") && rules.expired("fed.salt.limit");
    if (!limit_expired) {
      const Money threshold = rules.money("fed.salt.phasedown_threshold");
      const Money over = max(agi - (mfs ? divide(threshold, Decimal::from_int(2)) : threshold), Money{});
      limit = max(rules.money("fed.salt.limit") - multiply(over, rules.decimal("fed.salt.phasedown_rate")), minimum);
    }
    a.taxes_limit = mfs ? divide(limit, Decimal::from_int(2)) : limit;
    a.taxes_deducted = min(a.taxes, a.taxes_limit);
  }

  // Lines 8-10: home mortgage interest.
  a.interest = ex.mortgage_interest;

  // Lines 11-15: cash gifts within 60% of AGI (IRC 170(b)(1)(G)), then
  // carryovers, oldest first, within what the year's own gifts leave of
  // that limit (IRC 170(d)(1)(A)(i)), then the 0.5% floor (IRC
  // 170(b)(1)(I); Charitable Contribution Limitation Worksheet).
  a.gifts = ex.charitable_gifts;
  a.gifts_carryover_in = ex.charitable_carryover_total();
  if (a.gifts > Money{} || a.gifts_carryover_in > Money{}) {
    const GiftLimit g = gifts_within_limit(a.gifts, ex.charitable_carryover,
                                           multiply(base, rules.decimal("fed.charitable.cash_agi_limit")), h.tax_year,
                                           static_cast<int>(rules.integer("fed.charitable.carryover_years")),
                                           "charitable_carryover");
    a.gifts_over_limit = g.over_limit;
    a.gifts_carryover_used = g.carryover_used;
    a.gifts_carryover_expired = g.carryover_expired;
    a.gifts_carryover_next = g.carryover_next;
    a.gifts_floor = multiply(base, rules.decimal("fed.charitable.agi_floor"));
    const Money total = g.allowed + a.gifts_carryover_used;
    a.gifts_deducted = max(total - a.gifts_floor, Money{});
    if (a.gifts_over_limit > Money{}) {
      a.gifts_floor_carried = min(a.gifts_floor, total);
      a.gifts_carryover_next.push_back({h.tax_year, a.gifts_over_limit + a.gifts_floor_carried});
    }
  }

  // Line 18: the IRC 68 limitation (Itemized Deduction Worksheet), applied
  // after every other limit. Taxable income plus itemized deductions is AGI
  // less the senior deduction (no QBI deduction is modeled); the threshold
  // is where the top (37%) bracket starts.
  a.total_before_limit = a.medical + a.taxes_deducted + a.interest + a.gifts_deducted;
  if (a.total_before_limit > Money{}) {
    const std::string id = bracket_rule_id(rules, h.filing.status);
    const Rule& rule = rules.get(id);
    const Money top_start = rule.parsed_schedule ? rule.parsed_schedule->back().start
                                                 : schedule_from_rule(rules, id).back().start;
    const Money over_top = agi - senior - top_start;
    if (over_top > Money{}) {
      a.overall_limitation =
          multiply(min(a.total_before_limit, over_top), rules.decimal("fed.itemized.overall_limit_rate"));
    }
  }
  a.total = a.total_before_limit - a.overall_limitation;
  return a;
}

// Form 1040 line 12f (IRC 170(p)): for a household that does not itemize,
// cash gifts up to $1,000 ($2,000 joint), within 60% of AGI; not subject to
// the 0.5% floor. Zero before the provision applies (tax years before 2026).
namespace {

Money nonitemizer_charitable_deduction(Rules rules, const HouseholdYear& h, Money agi) {
  const bool joint = h.filing.status == FilingStatus::MarriedJoint;
  const std::string id = joint ? "fed.charitable.nonitemizer_limit.joint" : "fed.charitable.nonitemizer_limit.other";
  if (h.expenses.charitable_gifts == Money{} || !rules.has(id)) return Money{};
  const Money within_agi = multiply(max(agi, Money{}), rules.decimal("fed.charitable.cash_agi_limit"));
  return min(min(h.expenses.charitable_gifts, within_agi), rules.money(id));
}

int senior_individuals(const HouseholdYear& h) {
  int n = attained_age_by_year_end(h.primary.birth, 65, h.tax_year) ? 1 : 0;
  if (h.spouse && attained_age_by_year_end(h.spouse->birth, 65, h.tax_year)) ++n;
  return n;
}

}  // namespace

HouseholdTax federal_household_tax(Rules rules, const HouseholdYear& h) {
  if (rules.jurisdiction() != "us-federal") {
    throw RulesError("federal_household_tax needs us-federal rules, not " + rules.jurisdiction());
  }
  if (rules.tax_year() != h.tax_year) {
    throw RulesError("rules are for " + std::to_string(rules.tax_year()) + " but the household year is " +
                     std::to_string(h.tax_year));
  }
  validate_household(h);
  const HouseholdIncome& in = h.income;
  HouseholdTax out;
  out.filing = h.filing;

  // 1. Capital gains and losses (Schedule D lines 7, 15, 16, 21; IRC 1211(b)).
  out.net_short_term = in.short_term_capital_gains - in.capital_loss_carryover_short;
  out.net_long_term = in.long_term_capital_gains - in.capital_loss_carryover_long;
  out.net_capital_gain_or_loss = out.net_short_term + out.net_long_term;
  out.capital_gain_or_loss = out.net_capital_gain_or_loss;
  if (out.net_capital_gain_or_loss < Money{}) {
    const Money limit = rules.money(h.filing.status == FilingStatus::MarriedSeparate ? "fed.capital_loss_limit.mfs"
                                                                                       : "fed.capital_loss_limit.other");
    out.capital_gain_or_loss = -min(-out.net_capital_gain_or_loss, limit);
  }

  // Income other than Social Security. QCDs are excluded from income
  // (IRC 408(d)(8)).
  out.income_before_social_security = in.wages + in.taxable_interest + in.ordinary_dividends +
                                      out.capital_gain_or_loss + in.pensions_annuities +
                                      (in.ira_distributions - in.qualified_charitable_distributions) +
                                      in.roth_conversions + in.other_ordinary_income;

  // 2. Taxable Social Security. Worksheet 1 lines 3-5: income other than
  // benefits, plus tax-exempt interest.
  const SsTaxResult ss = taxable_social_security(
      rules, SsTaxInput{in.social_security_benefits, out.income_before_social_security + in.tax_exempt_interest,
                        in.adjustments, h.filing});
  out.provisional_income = ss.provisional_income;
  out.taxable_social_security = ss.taxable_benefits;

  // 3. AGI. Adjustments can exceed income; AGI can then be negative.
  out.agi = out.income_before_social_security + out.taxable_social_security - in.adjustments;

  // 4. Senior deduction; its MAGI is AGI here (no foreign exclusions modeled).
  out.senior_qualified_individuals = senior_individuals(h);
  const Money senior_magi = out.agi > Money{} ? out.agi : Money{};
  out.senior_deduction = senior_deduction(rules, h.filing, out.senior_qualified_individuals, senior_magi);

  // 5. Standard or itemized deduction. Itemizing gives up the non-itemizer
  // charitable deduction, so it pays only when Schedule A beats both.
  out.standard_deduction = standard_deduction(rules, h.filing.status, aged_or_blind_boxes(h));
  const Money nonitemizer = nonitemizer_charitable_deduction(rules, h, out.agi);
  std::optional<Money> itemized = h.itemized_deductions;
  if (h.expenses.any()) {
    out.schedule_a = figure_schedule_a(rules, h, out.agi, out.senior_deduction);
    itemized = out.schedule_a->total;
  }
  // 9. NIIT (IRC 1411). MAGI is AGI: no foreign exclusions are modeled.
  // Neither it nor IRMAA MAGI depends on the deduction.
  out.net_investment_income =
      max(in.taxable_interest + in.ordinary_dividends + out.capital_gain_or_loss, Money{});
  if (out.net_investment_income > Money{}) {
    const Money threshold = rules.money(niit_threshold_id(h.filing.status));
    const Money over = out.agi - threshold;
    if (over > Money{}) out.niit = multiply(min(out.net_investment_income, over), rules.decimal("niit.rate"));
  }

  // 10. IRMAA MAGI.
  out.irmaa_magi = out.agi + in.tax_exempt_interest;

  // 6-8 and 11, for one choice of deduction.
  const auto finish = [&](bool itemize, HouseholdTax& t) {
    t.itemized = itemize;
    t.deduction = itemize ? *itemized : t.standard_deduction;
    t.charitable_deduction = itemize ? Money{} : nonitemizer;
    // 6-7. Taxable income and tax.
    const Money taxable = t.agi - t.deduction - t.charitable_deduction - t.senior_deduction;
    t.taxable_income = taxable > Money{} ? taxable : Money{};
    apply_capital_gain_worksheet(rules, h.filing.status, in, t);
    // 8. AMT.
    apply_amt(rules, h, taxable, t);
    // 11. Carryovers to next year.
    carryovers(taxable, t);
  };
  const bool itemize = itemized && out.standard_deduction + nonitemizer < *itemized;
  const HouseholdTax before = out;
  finish(itemize, out);
  // A household may itemize even when Schedule A is smaller (IRC 63(e)).
  // That can pay when AMT is owed, which allows no standard deduction but
  // Schedule A's medical expenses, interest and gifts (Form 6251
  // instructions). Not with a given itemized_deductions total, whose taxes
  // AMT cannot add back.
  if (!itemize && out.schedule_a && out.amt.amt > Money{}) {
    HouseholdTax elected = before;
    finish(true, elected);
    if (elected.total_federal_tax() < out.total_federal_tax()) {
      elected.itemized_for_amt = true;
      out = std::move(elected);
    }
  }
  return out;
}

}  // namespace retiretier
