#include "retiretier/sankey.hpp"

#include <algorithm>

namespace retiretier {
namespace {

Money positive(Money m) { return m > Money{} ? m : Money{}; }

void add_node(std::vector<SankeyNode>& list, const char* id, const char* label, SankeyColumn col, Money amount) {
  if (amount > Money{}) {
    list.push_back(SankeyNode{id, label, col, amount});
  }
}

}  // namespace

Money CashflowSankey::source_total() const {
  Money sum;
  for (const auto& s : sources) sum += s.amount;
  return sum;
}

Money CashflowSankey::use_total() const {
  Money sum;
  for (const auto& u : uses) sum += u.amount;
  return sum;
}

CashflowSankey build_year_sankey(const PlanYear& y) {
  CashflowSankey out;
  out.year = y.year;
  out.hub = SankeyNode{"cashflow", "Household cashflow", SankeyColumn::Hub, Money{}};

  Money ss;
  Money trad_withdrawal;
  Money qcd_total;
  Money conversion;
  Money roth_withdrawal;
  Money roth_contribution;
  for (const auto& p : y.people) {
    ss += positive(p.social_security);
    trad_withdrawal += positive(p.withdrawal);
    qcd_total += positive(p.qcd);
    conversion += positive(p.conversion);
    roth_withdrawal += positive(p.roth_withdrawal);
    roth_contribution += positive(p.roth_contribution);
  }

  // Wages net of payroll Roth deferrals (pre-tax traditional deferrals are
  // already excluded from household.income.wages).
  const Money wages = positive(y.household.income.wages - roth_contribution);
  const Money pensions_other =
      positive(y.household.income.pensions_annuities) + positive(y.household.income.other_ordinary_income);

  // Investment income (taxable + tax-exempt interest, ordinary dividends, and
  // any recurring capital gains not already accounted for by brokerage sales or
  // home sales).
  // Harvests are sold and bought back: no cash moves, so their gains (and
  // the sales' own) are left out of income here.
  const Money recurring_ltcg =
      positive(y.household.income.long_term_capital_gains - positive(y.realized_gain) -
               positive(y.home_sale_gain_taxable) - positive(y.harvested_gain));
  const Money recurring_stcg = positive(y.household.income.short_term_capital_gains -
                                        positive(y.realized_short_term_gain));
  const Money interest_dividends = positive(y.household.income.taxable_interest) +
                                   positive(y.household.income.tax_exempt_interest) +
                                   positive(y.household.income.ordinary_dividends) + recurring_ltcg +
                                   recurring_stcg;

  const Money brokerage_sale = positive(y.brokerage_sale);

  // Real estate & one-off life events:
  // CashToBrokerage adds the same transfer to both event_cash_out and
  // event_brokerage_deposit; direct-to-brokerage HomeSale / OneOffInflow adds
  // only to event_brokerage_deposit.
  const Money event_out_pos = positive(y.event_cash_out);
  const Money event_brok_pos = positive(y.event_brokerage_deposit);
  const Money reinvest_from_cash = std::min(event_out_pos, event_brok_pos);
  const Money direct_brokerage_inflow = positive(event_brok_pos - reinvest_from_cash);
  const Money event_inflows = positive(y.event_cash_in) + direct_brokerage_inflow;
  const Money non_reinvest_event_out = positive(event_out_pos - reinvest_from_cash);

  // Left column (Sources).
  add_node(out.sources, "wages", "Wages & earned income", SankeyColumn::Source, wages);
  add_node(out.sources, "social_security", "Social Security", SankeyColumn::Source, ss);
  add_node(out.sources, "pensions_other", "Pensions & other income", SankeyColumn::Source, pensions_other);
  add_node(out.sources, "interest_dividends", "Interest & dividends", SankeyColumn::Source, interest_dividends);
  add_node(out.sources, "traditional_withdrawal", "Traditional IRA / 401(k)", SankeyColumn::Source, trad_withdrawal);
  add_node(out.sources, "roth_conversion_in", "Roth conversion (from Trad.)", SankeyColumn::Source, conversion);
  add_node(out.sources, "roth_withdrawal", "Roth withdrawals", SankeyColumn::Source, roth_withdrawal);
  add_node(out.sources, "brokerage_sale", "Brokerage sales", SankeyColumn::Source, brokerage_sale);
  add_node(out.sources, "event_inflows", "Home sale & one-off inflows", SankeyColumn::Source, event_inflows);

  // Right column (Uses, before surplus/reinvestment balancing).
  const Money spending = positive(y.spending);
  const Money federal_tax = positive(y.federal.total_federal_tax()) + positive(y.payroll_tax) + positive(y.early_withdrawal_penalty);
  const Money state_tax = y.state ? positive(y.state->tax) : Money{};
  const Money healthcare = positive(y.irmaa_surcharge) + positive(y.health_premiums);
  const Money mortgage_events = positive(y.mortgage_payment) + non_reinvest_event_out;

  add_node(out.uses, "spending", "Spending", SankeyColumn::Use, spending);
  add_node(out.uses, "federal_tax", "Federal & payroll tax", SankeyColumn::Use, federal_tax);
  add_node(out.uses, "state_tax", "State tax", SankeyColumn::Use, state_tax);
  add_node(out.uses, "healthcare", "IRMAA & healthcare", SankeyColumn::Use, healthcare);
  add_node(out.uses, "mortgage_events", "Mortgage & one-off outflows", SankeyColumn::Use, mortgage_events);
  add_node(out.uses, "qcd", "QCD (charity)", SankeyColumn::Use, qcd_total);
  add_node(out.uses, "roth_conversion_out", "Roth conversion", SankeyColumn::Use, conversion);

  // Balance inflows and outflows in exact integer cents.
  const Money reinvest_base = reinvest_from_cash + direct_brokerage_inflow;
  const Money in_before = out.source_total();
  const Money out_before = out.use_total() + reinvest_base;
  const Money diff = in_before - out_before;

  Money surplus_total = reinvest_base;
  if (diff > Money{}) {
    surplus_total += diff;
  } else if (diff < Money{}) {
    const Money deficit = -diff;
    const Money unfunded_amt = std::min(deficit, positive(y.unfunded));
    const Money cash_draw = deficit - unfunded_amt;
    add_node(out.sources, "cash_drawdown", "Cash drawdown", SankeyColumn::Source, cash_draw);
    add_node(out.sources, "unfunded", "Unfunded shortfall", SankeyColumn::Source, unfunded_amt);
  }

  add_node(out.uses, "surplus", "Surplus / reinvestment", SankeyColumn::Use, surplus_total);

  out.total = out.source_total();
  out.hub.amount = out.total;

  out.flows.reserve(out.sources.size() + out.uses.size());
  for (const auto& s : out.sources) {
    out.flows.push_back(SankeyFlow{s.id, out.hub.id, s.amount});
  }
  for (const auto& u : out.uses) {
    out.flows.push_back(SankeyFlow{out.hub.id, u.id, u.amount});
  }

  return out;
}

nlohmann::json sankey_to_json(const CashflowSankey& s) {
  auto encode_nodes = [](const std::vector<SankeyNode>& nodes) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& n : nodes) {
      arr.push_back({{"id", n.id}, {"label", n.label}, {"amount", n.amount.cents()}});
    }
    return arr;
  };
  nlohmann::json flows = nlohmann::json::array();
  for (const auto& f : s.flows) {
    flows.push_back({{"from", f.from}, {"to", f.to}, {"amount", f.amount.cents()}});
  }
  return {{"year", s.year},
          {"total", s.total.cents()},
          {"sources", encode_nodes(s.sources)},
          {"hub", {{"id", s.hub.id}, {"label", s.hub.label}, {"amount", s.hub.amount.cents()}}},
          {"uses", encode_nodes(s.uses)},
          {"flows", flows}};
}

}  // namespace retiretier
