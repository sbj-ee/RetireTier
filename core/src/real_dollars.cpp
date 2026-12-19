#include "retiretier/real_dollars.hpp"

#include <stdexcept>

namespace retiretier {

namespace {
constexpr detail::i128 kScale = static_cast<detail::i128>(1000000000) * 1000000000;  // 10^18
}

Deflator::Deflator(const Decimal& inflation, int start_year, int end_year)
    : inflation_(inflation), start_year_(start_year) {
  const detail::i128 den = inflation.denominator();
  const detail::i128 one_plus = den + inflation.units();
  if (one_plus <= 0) throw std::invalid_argument("inflation must be above -1");
  if (end_year < start_year) throw std::invalid_argument("Deflator: end_year before start_year");
  // Factors for k = 0 .. (end_year - start_year + 1).
  factors_.push_back(kScale);
  for (int k = 1; k <= end_year - start_year + 1; ++k) {
    factors_.push_back(detail::round_div(factors_.back() * den, one_plus));
  }
}

Money Deflator::apply(Money m, int k) const {
  if (k < 0 || static_cast<std::size_t>(k) >= factors_.size()) {
    throw std::out_of_range("Deflator: year outside the plan");
  }
  return Money::from_cents(detail::to_i64(detail::round_div(static_cast<detail::i128>(m.cents()) * factors_[static_cast<std::size_t>(k)], kScale)));
}

Decimal plan_inflation(const Plan& plan) { return plan.inflation.value_or(plan.rules_growth.cpi_u); }

PlanResult to_start_year_dollars(const Plan& plan, const PlanResult& result, const Decimal& inflation) {
  const Deflator d(inflation, plan.start_year, plan.end_year);
  PlanResult r = result;
  r.total_federal = r.total_state = r.total_irmaa = r.total_payroll = r.total = r.total_unfunded = Money{};
  r.total_health_premiums = r.total_premium_tax_credit = Money{};
  for (auto& y : r.years) {
    const int yr = y.year;
    const auto f = [&](Money& m) { m = d.flow(m, yr); };
    const auto e = [&](Money& m) { m = d.end_of_year(m, yr); };
    for (auto& p : y.people) {
      for (Money* m : {&p.rmd, &p.qcd, &p.withdrawal, &p.spending_withdrawal, &p.conversion, &p.roth_withdrawal,
                       &p.social_security, &p.social_security_monthly, &p.marketplace_premium,
                       &p.marketplace_benchmark, &p.wages, &p.traditional_contribution, &p.roth_contribution,
                       &p.employer_match, &p.pension_lump_sum, &p.traditional_start, &p.roth_start}) {
        f(*m);  // a start-of-year balance is a flow at the start of the year
      }
      e(p.traditional_end);
      e(p.roth_end);
    }
    auto& t = y.federal;
    for (Money* m : {&t.net_short_term, &t.net_long_term, &t.net_capital_gain_or_loss, &t.capital_gain_or_loss,
                     &t.income_before_social_security, &t.provisional_income, &t.taxable_social_security, &t.agi,
                     &t.standard_deduction, &t.deduction, &t.senior_deduction, &t.taxable_income,
                     &t.ordinary_taxable_income, &t.preferential_income, &t.taxed_at_0, &t.taxed_at_15,
                     &t.taxed_at_20, &t.federal_income_tax, &t.net_investment_income, &t.niit, &t.irmaa_magi}) {
      f(*m);
    }
    e(t.capital_loss_carryover_short_next);
    e(t.capital_loss_carryover_long_next);
    if (y.state) {
      f(y.state->tax);
      f(y.state->married_couple_credit);
    }
    for (Money* m : {&y.irmaa_surcharge, &y.irmaa_part_d, &y.payroll.oasdi, &y.payroll.medicare,
                     &y.payroll.additional_medicare, &y.payroll_tax, &y.total_tax, &y.spending, &y.cash_start,
                     &y.cash_interest, &y.unfunded,
                     &y.brokerage_start, &y.dividends, &y.brokerage_interest, &y.brokerage_sale, &y.realized_gain,
                     &y.health_premiums, &y.roth_for_limit}) {
      f(*m);
    }
    for (Money* m : {&y.cash_end, &y.brokerage_end, &y.brokerage_basis_end, &y.capital_loss_carryover_next.short_term,
                     &y.capital_loss_carryover_next.long_term, &y.capital_loss_carryover_next.wi_short_term,
                     &y.capital_loss_carryover_next.wi_long_term}) {
      e(*m);
    }
    for (auto& cb : y.cash_buckets) {
      for (Money* m : {&cb.start, &cb.interest, &cb.withdrawal, &cb.deposit}) f(*m);
      e(cb.end);
    }
    for (auto& bb : y.brokerage_buckets) {
      for (Money* m : {&bb.start, &bb.interest, &bb.dividends, &bb.sale, &bb.realized_gain}) f(*m);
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
    r.total += y.total_tax;
    r.total_unfunded += y.unfunded;
    r.total_health_premiums += y.health_premiums;
    if (y.premium_tax_credit) r.total_premium_tax_credit += y.premium_tax_credit->credit;
  }
  const int last = plan.end_year;
  for (Money* m : {&r.ending_traditional, &r.ending_roth, &r.ending_cash, &r.ending_brokerage,
                   &r.ending_brokerage_basis}) {
    *m = d.end_of_year(*m, last);
  }
  if (r.ending_after_tax) r.ending_after_tax = d.end_of_year(*r.ending_after_tax, last);
  return r;
}

}  // namespace retiretier
