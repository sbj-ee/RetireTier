#include "retiretier/heir_estate.hpp"

namespace retiretier {

Decimal heir_marginal_rate(const Plan& plan) {
  return plan.heir_marginal_rate.value_or(Decimal::parse(kDefaultHeirMarginalRate));
}

HeirEstateSummary heir_estate(const Plan& plan, const PlanResult& result) {
  HeirEstateSummary h;
  h.traditional = result.ending_traditional;
  h.roth = result.ending_roth;
  h.brokerage = result.ending_brokerage;
  h.brokerage_basis = result.ending_brokerage_basis;
  h.brokerage_gain_stepped_up = max(result.ending_brokerage - result.ending_brokerage_basis, Money{});
  h.cash = result.ending_cash;
  h.mortgage = result.ending_mortgage_balance;
  h.gross_ending = h.traditional + h.roth + h.brokerage + h.cash;
  h.heir_marginal_rate = heir_marginal_rate(plan);
  h.heir_rate_is_default = !plan.heir_marginal_rate.has_value();
  h.traditional_heir_tax = multiply(max(h.traditional, Money{}), h.heir_marginal_rate);
  h.traditional_after_tax = h.traditional - h.traditional_heir_tax;
  h.net_after_tax_estate = h.gross_ending - h.traditional_heir_tax;
  return h;
}

}  // namespace retiretier
