#include "retiretier/real_dollars.hpp"

#include <algorithm>
#include <stdexcept>

namespace retiretier {

namespace {
constexpr detail::i128 kScale = static_cast<detail::i128>(1000000000) * 1000000000;  // 10^18
}

Deflator::Deflator(const Decimal& inflation, int start_year, int end_year)
    : Deflator(inflation, start_year, end_year, start_year) {}

Deflator::Deflator(const Decimal& inflation, int start_year, int end_year, int base_year)
    : Deflator(inflation, start_year, end_year, base_year, {}) {}

Deflator::Deflator(const Decimal& inflation, int start_year, int end_year, int base_year,
                   const std::map<int, Decimal>& by_year)
    : inflation_(inflation), by_year_(by_year), base_year_(base_year) {
  if (end_year < start_year) throw std::invalid_argument("Deflator: end_year before start_year");
  build(start_year, end_year);
}

void Deflator::build(int first_year, int last_year) {
  // The inflation during a year: (1 + it) as one_plus / den.
  const auto rate = [&](int year) -> const Decimal& {
    const auto it = by_year_.find(year);
    return it == by_year_.end() ? inflation_ : it->second;
  };
  const auto den_of = [&](int year) { return static_cast<detail::i128>(rate(year).denominator()); };
  const auto one_plus_of = [&](int year) {
    const detail::i128 v = den_of(year) + rate(year).units();
    if (v <= 0) throw std::invalid_argument("inflation must be above -1");
    return v;
  };
  (void)one_plus_of(base_year_);
  // Exponents used: k = year - base_year for flows, one more for end-of-year
  // balances. When base_year is the start year, k runs from 0 as before.
  const int lo = std::min(0, first_year - base_year_);
  const int hi = std::max(0, last_year - base_year_ + 1);
  first_k_ = lo;
  factors_.assign(static_cast<std::size_t>(hi - lo + 1), kScale);
  const auto at = [&](int k) -> detail::i128& { return factors_[static_cast<std::size_t>(k - lo)]; };
  // Step k takes out the inflation during year base_year + k - 1.
  for (int k = 1; k <= hi; ++k) {
    const int y = base_year_ + k - 1;
    at(k) = detail::round_div(at(k - 1) * den_of(y), one_plus_of(y));
  }
  // Negative k: multiply by (1 + inflation) each step back.
  for (int k = -1; k >= lo; --k) {
    const int y = base_year_ + k;
    at(k) = detail::round_div(at(k + 1) * one_plus_of(y), den_of(y));
  }
}

Money Deflator::apply(Money m, int k) const {
  const long long idx = static_cast<long long>(k) - first_k_;
  if (idx < 0 || static_cast<std::size_t>(idx) >= factors_.size()) {
    throw std::out_of_range("Deflator: year outside the plan");
  }
  return Money::from_cents(detail::to_i64(
      detail::round_div(static_cast<detail::i128>(m.cents()) * factors_[static_cast<std::size_t>(idx)], kScale)));
}

Decimal plan_inflation(const Plan& plan) { return plan.inflation.value_or(plan.rules_growth.cpi_u); }

PlanResult to_start_year_dollars(const Plan& plan, const PlanResult& result, const Decimal& inflation) {
  return to_base_year_dollars(plan, result, inflation, plan.start_year);
}

PlanResult to_base_year_dollars(const Plan& plan, const PlanResult& result, const Decimal& inflation, int base_year) {
  const Deflator d(inflation, plan.start_year, plan.end_year, base_year, plan.inflation_by_year);
  PlanResult r = result;
  r.total_federal = r.total_state = r.total_irmaa = r.total_payroll = r.total_early_withdrawal_penalty = r.total = r.total_unfunded = Money{};
  r.total_health_premiums = r.total_premium_tax_credit = Money{};
  for (auto& y : r.years) {
    const int yr = y.year;
    const auto f = [&](Money& m) { m = d.flow(m, yr); };
    const auto e = [&](Money& m) { m = d.end_of_year(m, yr); };
    for (auto& p : y.people) {
      for (Money* m : {&p.rmd, &p.qcd, &p.withdrawal, &p.spending_withdrawal, &p.conversion, &p.roth_withdrawal,
                       &p.social_security, &p.social_security_monthly, &p.marketplace_premium,
                       &p.marketplace_benchmark, &p.wages, &p.traditional_contribution, &p.roth_contribution,
                       &p.employer_match, &p.pension_lump_sum, &p.sepp_withdrawal, &p.rule_of_55_exempt,
                       &p.sepp_exempt, &p.roth_basis_withdrawn, &p.roth_earnings_withdrawn,
                       &p.early_withdrawal_penalty, &p.traditional_start, &p.roth_start}) {
        f(*m);  // a start-of-year balance is a flow at the start of the year
      }
      e(p.traditional_end);
      e(p.roth_end);
      e(p.roth_basis_end);
    }
    auto& t = y.federal;
    for (Money* m : {&t.net_short_term, &t.net_long_term, &t.net_capital_gain_or_loss, &t.capital_gain_or_loss,
                     &t.income_before_social_security, &t.provisional_income, &t.taxable_social_security, &t.agi,
                     &t.standard_deduction, &t.deduction, &t.senior_deduction, &t.taxable_income,
                     &t.ordinary_taxable_income, &t.preferential_income, &t.taxed_at_0, &t.taxed_at_15,
                     &t.taxed_at_20, &t.federal_income_tax, &t.net_investment_income, &t.niit, &t.irmaa_magi,
                     &t.amt.income_before_adjustments, &t.amt.taxes_or_standard_deduction,
                     &t.amt.overall_limitation, &t.amt.separate_return_addition, &t.amt.amti, &t.amt.exemption,
                     &t.amt.taxable_excess, &t.amt.tentative_minimum_tax, &t.amt.regular_tax, &t.amt.amt}) {
      f(*m);
    }
    e(t.capital_loss_carryover_short_next);
    e(t.capital_loss_carryover_long_next);
    if (y.state) {
      f(y.state->tax);
      f(y.state->married_couple_credit);
    }
    for (Money* m : {&y.irmaa_surcharge, &y.irmaa_part_d, &y.payroll.oasdi, &y.payroll.medicare,
                     &y.payroll.additional_medicare, &y.payroll_tax, &y.early_withdrawal_penalty, &y.total_tax, &y.spending, &y.cash_start,
                     &y.cash_interest, &y.unfunded,
                     &y.brokerage_start, &y.dividends, &y.brokerage_interest, &y.brokerage_sale, &y.planned_sale, &y.realized_gain,
                     &y.realized_short_term_gain, &y.harvested_loss, &y.harvested_loss_short_term, &y.harvested_gain,
                     &y.health_premiums, &y.roth_for_limit, &y.event_cash_in, &y.event_cash_out,
                     &y.event_brokerage_deposit, &y.home_sale_gain_excluded, &y.home_sale_gain_taxable,
                     &y.mortgage_payment, &y.mortgage_interest, &y.mortgage_principal, &y.taxable_gifts}) {
      f(*m);
    }
    for (Money* m : {&y.cash_end, &y.brokerage_end, &y.brokerage_basis_end, &y.mortgage_balance_end, &y.estate, &y.estate_exclusion,
                     &y.estate_deductions, &y.estate_charity, &y.estate_taxable, &y.estate_adjusted_taxable_gifts,
                     &y.estate_tax, &y.estate_tax_on_ird,
                     &y.capital_loss_carryover_next.short_term,
                     &y.capital_loss_carryover_next.long_term, &y.capital_loss_carryover_next.wi_short_term,
                     &y.capital_loss_carryover_next.wi_long_term}) {
      e(*m);
    }
    for (auto& cb : y.cash_buckets) {
      for (Money* m : {&cb.start, &cb.interest, &cb.withdrawal, &cb.deposit, &cb.redeemed_interest}) f(*m);
      e(cb.deferred_interest_end);
      e(cb.end);
    }
    for (auto& bb : y.brokerage_buckets) {
      for (Money* m : {&bb.start, &bb.interest, &bb.dividends, &bb.sale, &bb.realized_gain, &bb.realized_short_term_gain,
                        &bb.harvested_loss, &bb.harvested_loss_short_term, &bb.harvested_gain}) {
        f(*m);
      }
      e(bb.end);
      e(bb.basis_end);
    }
    if (y.irmaa_magi_cap) f(*y.irmaa_magi_cap);
    if (y.aca_income_cap) f(*y.aca_income_cap);
    if (y.premium_tax_credit) {
      auto& c = *y.premium_tax_credit;
      for (Money* m : {&c.household_income, &c.poverty_line, &c.annual_contribution, &c.monthly_contribution,
                       &c.enrollment_premiums, &c.credit}) {
        f(*m);
      }
    }
    r.total_federal += t.total_federal_tax();
    r.total_state += y.state ? y.state->tax : Money{};
    r.total_irmaa += y.irmaa_surcharge;
    r.total_payroll += y.payroll_tax;
    r.total_early_withdrawal_penalty += y.early_withdrawal_penalty;
    r.total += y.total_tax;
    r.total_unfunded += y.unfunded;
    r.total_health_premiums += y.health_premiums;
    if (y.premium_tax_credit) r.total_premium_tax_credit += y.premium_tax_credit->credit;
  }
  const int last = plan.end_year;
  for (Money* m : {&r.ending_traditional, &r.ending_roth, &r.ending_cash, &r.ending_brokerage,
                   &r.ending_brokerage_basis, &r.ending_mortgage_balance, &r.ending_estate,
                   &r.ending_estate_tax, &r.ending_estate_tax_on_ird, &r.ending_estate_charity}) {
    *m = d.end_of_year(*m, last);
  }
  if (r.ending_after_tax) r.ending_after_tax = d.end_of_year(*r.ending_after_tax, last);
  return r;
}

}  // namespace retiretier
