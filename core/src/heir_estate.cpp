#include "retiretier/heir_estate.hpp"

#include "retiretier/int128.hpp"

namespace retiretier {

namespace {

// amount x part / whole, rounded to the cent; all of it when part is whole.
Money share_of(Money amount, Money part, Money whole) {
  if (amount <= Money{} || part <= Money{} || whole <= Money{}) return Money{};
  if (part >= whole) return amount;
  const detail::i128 n = static_cast<detail::i128>(amount.cents()) * part.cents();
  return Money::from_cents(detail::to_i64(detail::round_div(n, whole.cents())));
}

}  // namespace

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
  h.ird_deduction = min(max(result.ending_estate_tax_on_ird, Money{}), max(h.traditional, Money{}));
  h.traditional_heir_tax = multiply(max(h.traditional, Money{}) - h.ird_deduction, h.heir_marginal_rate);
  h.traditional_after_tax = h.traditional - h.traditional_heir_tax;
  h.estate_tax = share_of(result.ending_estate_tax, h.gross_ending, result.ending_estate);
  h.charity = share_of(result.ending_estate_charity, h.gross_ending, result.ending_estate);
  h.net_after_tax_estate = h.gross_ending - h.traditional_heir_tax - h.estate_tax - h.charity;
  return h;
}

}  // namespace retiretier
