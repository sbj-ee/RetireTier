#include "retiretier/report.hpp"

#include <algorithm>
#include <optional>

#include "retiretier/real_dollars.hpp"
#include "retiretier/sankey.hpp"
#include "retiretier/heir_estate.hpp"

#include <stdexcept>
#include <string_view>

#include "retiretier/report_template.hpp"
#include "retiretier/version.hpp"

namespace retiretier {
namespace {

using nlohmann::json;

json cents(Money m) { return m.cents(); }

// The household's IRMAA tier this year: the highest computed tier among the
// people; null when nobody's tier is known (not on Medicare, or no MAGI on
// record).
json irmaa_tier_json(const PlanYear& y) {
  std::optional<int> tier;
  for (const auto& p : y.people) {
    if (p.irmaa.computed()) tier = std::max(tier.value_or(0), p.irmaa.year().tier);
  }
  return tier ? json(*tier) : json(nullptr);
}

json year_json(const PlanYear& y) {
  Money rmd, qcd, withdrawn, converted, ss, trad, roth;
  json people = json::array();
  for (const auto& p : y.people) {
    rmd += p.rmd;
    qcd += p.qcd;
    withdrawn += p.withdrawal;
    converted += p.conversion;
    ss += p.social_security;
    trad += p.traditional_end;
    roth += p.roth_end;
    people.push_back({{"name", p.name},
                      {"age", p.age},
                      {"alive", p.alive},
                      {"traditional_start", cents(p.traditional_start)},
                      {"rmd", cents(p.rmd)},
                      {"withdrawn", cents(p.withdrawal)},
                      {"converted", cents(p.conversion)},
                      {"roth_withdrawn", cents(p.roth_withdrawal)},
                      {"pension_lump_sum", cents(p.pension_lump_sum)},
                      {"sepp_withdrawn", cents(p.sepp_withdrawal)},
                      {"rule_of_55_exempt", cents(p.rule_of_55_exempt)},
                      {"sepp_exempt", cents(p.sepp_exempt)},
                      {"roth_basis_withdrawn", cents(p.roth_basis_withdrawn)},
                      {"roth_earnings_withdrawn", cents(p.roth_earnings_withdrawn)},
                      {"roth_basis_end", cents(p.roth_basis_end)},
                      {"early_withdrawal_penalty", cents(p.early_withdrawal_penalty)},
                      {"traditional_end", cents(p.traditional_end)},
                      {"roth_end", cents(p.roth_end)}});
  }
  json j{{"year", y.year},
         {"filing", status_key(y.filing.status)},
         {"people", people},
         {"investment_return", y.investment_return.to_string()},
         {"rmd", cents(rmd)},
         {"qcd", cents(qcd)},
         {"withdrawn", cents(withdrawn)},
         {"converted", cents(converted)},
         {"social_security", cents(ss)},
         {"agi", cents(y.federal.agi)},
         {"federal", cents(y.federal.total_federal_tax())},
         {"amt", cents(y.federal.amt.amt)},  // part of federal
         {"state", cents(y.state ? y.state->tax : Money{})},
         {"magi", cents(y.federal.irmaa_magi)},
         {"irmaa", cents(y.irmaa_surcharge)},
         {"irmaa_tier", irmaa_tier_json(y)},
         {"irmaa_part_d", cents(y.irmaa_part_d)},
         {"irmaa_unknown", y.irmaa_unknown},
         {"payroll", cents(y.payroll_tax)},
         {"early_withdrawal_penalty", cents(y.early_withdrawal_penalty)},
         {"total_tax", cents(y.total_tax)},
         {"spending", cents(y.spending)},
         {"cash_end", cents(y.cash_end)},
         {"unfunded", cents(y.unfunded)},
         {"health_premiums", cents(y.health_premiums)},
         {"premium_tax_credit", y.premium_tax_credit ? cents(y.premium_tax_credit->credit) : json(0)},
         {"dividends", cents(y.dividends)},
         {"brokerage_interest", cents(y.brokerage_interest)},
         {"brokerage_sale", cents(y.brokerage_sale)},
         {"realized_gain", cents(y.realized_gain)},
         {"realized_short_term_gain", cents(y.realized_short_term_gain)},
         {"harvested_loss", cents(y.harvested_loss)},
         {"harvested_loss_short_term", cents(y.harvested_loss_short_term)},
         {"harvested_gain", cents(y.harvested_gain)},
         {"capital_loss_carryover",
          cents(y.capital_loss_carryover_next.short_term + y.capital_loss_carryover_next.long_term)},
         {"brokerage_end", cents(y.brokerage_end)},
         {"traditional_end", cents(trad)},
         {"roth_end", cents(roth)},
         {"event_cash_in", cents(y.event_cash_in)},
         {"event_cash_out", cents(y.event_cash_out)},
         {"event_brokerage_deposit", cents(y.event_brokerage_deposit)},
         {"home_sale_gain_excluded", cents(y.home_sale_gain_excluded)},
         {"home_sale_gain_taxable", cents(y.home_sale_gain_taxable)},
         {"mortgage_payment", cents(y.mortgage_payment)},
         {"mortgage_interest", cents(y.mortgage_interest)},
         {"mortgage_principal", cents(y.mortgage_principal)},
         {"mortgage_balance_end", cents(y.mortgage_balance_end)},
         {"estate", cents(y.estate)},
         {"estate_exclusion", cents(y.estate_exclusion)},
         {"estate_deductions", cents(y.estate_deductions)},
         {"estate_charity", cents(y.estate_charity)},
         {"estate_taxable", cents(y.estate_taxable)},
         {"estate_adjusted_taxable_gifts", cents(y.estate_adjusted_taxable_gifts)},
         {"estate_tax", cents(y.estate_tax)},
         {"estate_tax_on_ird", cents(y.estate_tax_on_ird)},
         {"taxable_gifts", cents(y.taxable_gifts)},
         {"federal_rules", y.federal_rules},
         {"state_rules", y.state_rules},
         {"notes", y.notes},
         {"sankey", sankey_to_json(build_year_sankey(y))}};
  if (!y.cash_buckets.empty()) {
    json arr = json::array();
    for (const auto& cb : y.cash_buckets) {
      json obj{{"name", cb.name},
               {"tax_treatment", tax_treatment_key(cb.tax_treatment)},
               {"state_tax_exempt", cb.state_tax_exempt},
               {"exclude_from_withdrawals", cb.exclude_from_withdrawals},
               {"start", cents(cb.start)},
               {"interest", cents(cb.interest)},
               {"withdrawal", cents(cb.withdrawal)},
               {"deposit", cents(cb.deposit)},
               {"end", cents(cb.end)}};
      if (cb.tax_treatment == BucketTaxTreatment::IBond) {
        obj["redeemed_interest"] = cents(cb.redeemed_interest);
        obj["deferred_interest_end"] = cents(cb.deferred_interest_end);
      }
      arr.push_back(std::move(obj));
    }
    j["cash_buckets"] = std::move(arr);
  }
  if (!y.brokerage_buckets.empty()) {
    json arr = json::array();
    for (const auto& bb : y.brokerage_buckets) {
      arr.push_back({{"name", bb.name},
                     {"tax_treatment", tax_treatment_key(bb.tax_treatment)},
                     {"state_tax_exempt", bb.state_tax_exempt},
                     {"start", cents(bb.start)},
                     {"interest", cents(bb.interest)},
                     {"dividends", cents(bb.dividends)},
                     {"sale", cents(bb.sale)},
                     {"realized_gain", cents(bb.realized_gain)},
                     {"realized_short_term_gain", cents(bb.realized_short_term_gain)},
                     {"harvested_loss", cents(bb.harvested_loss)},
                     {"harvested_loss_short_term", cents(bb.harvested_loss_short_term)},
                     {"harvested_gain", cents(bb.harvested_gain)},
                     {"end", cents(bb.end)},
                     {"basis_end", cents(bb.basis_end)}});
    }
    j["brokerage_buckets"] = std::move(arr);
  }
  return j;
}

json heir_estate_json(const HeirEstateSummary& h) {
  return {{"traditional", cents(h.traditional)},
          {"ird_deduction", cents(h.ird_deduction)},
          {"traditional_heir_tax", cents(h.traditional_heir_tax)},
          {"traditional_after_tax", cents(h.traditional_after_tax)},
          {"roth", cents(h.roth)},
          {"brokerage", cents(h.brokerage)},
          {"brokerage_basis", cents(h.brokerage_basis)},
          {"brokerage_gain_stepped_up", cents(h.brokerage_gain_stepped_up)},
          {"cash", cents(h.cash)},
          {"mortgage", cents(h.mortgage)},
          {"gross_ending", cents(h.gross_ending)},
          {"estate_tax", cents(h.estate_tax)},
          {"charity", cents(h.charity)},
          {"net_after_tax_estate", cents(h.net_after_tax_estate)},
          {"heir_marginal_rate", h.heir_marginal_rate.to_string()},
          {"heir_rate_is_default", h.heir_rate_is_default}};
}

json plan_json(const NamedPlan& np, const PlanResult& r) {
  const Plan& p = np.plan;
  json people = json::array();
  for (const auto& person : p.people) {
    json j{{"name", person.name}, {"birth_year", person.birth.year}};
    if (person.retirement_date) j["retirement_date"] = person.retirement_date->to_string();
    if (person.death_date) j["death_date"] = person.death_date->to_string();
    people.push_back(j);
  }
  json years = json::array();
  for (const auto& y : r.years) years.push_back(year_json(y));
  bool has_marketplace = false;
  for (const auto& person : p.people) has_marketplace = has_marketplace || person.marketplace_benchmark_premium.has_value();
  json j{{"name", np.name},
         {"start_year", p.start_year},
         {"end_year", p.end_year},
         {"filing", status_key(p.filing.status)},
         {"state", p.state ? json(*p.state) : json(nullptr)},
         {"people", people},
         {"has_spending", p.spending.has_value()},
         {"has_brokerage", p.has_brokerage()},
         {"has_marketplace", has_marketplace},
         {"has_life_events", !p.life_events.empty() || !p.mortgages.empty()},
         {"totals",
          {{"federal", cents(r.total_federal)},
           {"state", cents(r.total_state)},
           {"irmaa", cents(r.total_irmaa)},
           {"payroll", cents(r.total_payroll)},
           {"early_withdrawal_penalty", cents(r.total_early_withdrawal_penalty)},
           {"tax", cents(r.total)},
           {"unfunded", cents(r.total_unfunded)},
           {"health_premiums", cents(r.total_health_premiums)},
           {"premium_tax_credit", cents(r.total_premium_tax_credit)}}},
         {"irmaa_unknown", r.irmaa_unknown},
         {"any_projected_rules", r.any_projected_rules},
         {"estate_over_exclusion_from",
          r.estate_over_exclusion_from ? json(*r.estate_over_exclusion_from) : json(nullptr)},
         {"ending",
          {{"traditional", cents(r.ending_traditional)},
           {"roth", cents(r.ending_roth)},
           {"cash", cents(r.ending_cash)},
           {"brokerage", cents(r.ending_brokerage)},
           {"mortgage", cents(r.ending_mortgage_balance)},
           {"estate", cents(r.ending_estate)},
           {"estate_tax", cents(r.ending_estate_tax)},
           {"estate_tax_on_ird", cents(r.ending_estate_tax_on_ird)},
           {"estate_charity", cents(r.ending_estate_charity)},
           {"after_tax", r.ending_after_tax ? cents(*r.ending_after_tax) : json(nullptr)}}},
         {"ending_traditional_tax_rate",
          p.ending_traditional_tax_rate ? json(p.ending_traditional_tax_rate->to_string()) : json(nullptr)},
         {"heir_estate", heir_estate_json(heir_estate(p, r))},
         {"years", years}};
  if (r.any_projected_rules) {
    j["rules_growth"] = {{"cpi_u", p.rules_growth.cpi_u.to_string()},
                         {"chained_cpi_u", p.rules_growth.chained_cpi_u.to_string()},
                         {"part_b_premium", p.rules_growth.part_b_premium.to_string()},
                         {"awi", p.rules_growth.awi.to_string()},
                         {"part_d_premium", p.rules_growth.part_d_premium.to_string()}};
  }
  return j;
}

json stress_json(const ReportStress& s) {
  const auto summary = summarize_stress(s.result);
  json plans = json::array();
  for (std::size_t k = 0; k < summary.size(); ++k) {
    const auto& p = summary[k];
    json short_runs = json::array();
    for (std::size_t i : p.short_runs) {
      short_runs.push_back({{"run", s.result.sequences[i].label},
                            {"first_unfunded_year", *s.result.plans[k].runs[i].first_unfunded_year}});
    }
    json bands = json::array();
    for (const auto& b : s.result.plans[k].bands) {
      bands.push_back({{"year", b.year},
                       {"p10", cents(b.p10)},
                       {"p25", cents(b.p25)},
                       {"p50", cents(b.p50)},
                       {"p75", cents(b.p75)},
                       {"p90", cents(b.p90)},
                       {"p10_real", cents(b.p10_real)},
                       {"p25_real", cents(b.p25_real)},
                       {"p50_real", cents(b.p50_real)},
                       {"p75_real", cents(b.p75_real)},
                       {"p90_real", cents(b.p90_real)}});
    }
    plans.push_back({{"name", p.name},
                     {"funded", p.funded},
                     {"beats_base", p.beats_base ? json(*p.beats_base) : json(nullptr)},
                     {"p10", cents(p.p10)},
                     {"p25", cents(p.p25)},
                     {"p50", cents(p.p50)},
                     {"p75", cents(p.p75)},
                     {"p90", cents(p.p90)},
                     {"median_tax", cents(p.median_tax)},
                     {"worst_run", s.result.sequences[p.worst].label},
                     {"worst_ending", cents(s.result.plans[k].runs[p.worst].ending_after_tax_real)},
                     {"short_runs", short_runs},
                     {"bands", bands}});
    if (const auto& pr = s.result.plans[k]; !pr.own_stock_shares.empty()) {
      plans.back()["own_stock_shares"] = pr.own_stock_shares;
      plans.back()["stocks_at_start"] = pr.stocks_at_start ? json(pr.stocks_at_start->to_string()) : json(nullptr);
      plans.back()["stocks_at_end"] = pr.stocks_at_end ? json(pr.stocks_at_end->to_string()) : json(nullptr);
    }
    if (p.guardrails) {
      plans.back()["guardrails"] = {{"runs_with_cuts", p.runs_with_cuts},
                                    {"runs_with_raises", p.runs_with_raises},
                                    {"median_spending_real", cents(p.median_spending_real)},
                                    {"planned_spending_real", cents(p.planned_spending_real)},
                                    {"lowest_spending_p10", cents(p.lowest_spending_p10)},
                                    {"lowest_spending_p50", cents(p.lowest_spending_p50)}};
    }
  }
  const bool bootstrap = s.spec.method == StressSpec::Method::Bootstrap;
  const bool parametric = s.spec.method == StressSpec::Method::Parametric;
  const char* method_str = parametric ? "parametric" : (bootstrap ? "bootstrap" : "historical");
  json j{{"method", method_str},
         {"runs", s.result.sequences.size()},
         {"inflation", s.spec.inflation.to_string()},
         {"historical_inflation", s.spec.historical_inflation},
         {"fee", s.spec.fee.to_string()},
         {"plans", plans}};
  if (parametric) {
    j["mean_return"] = s.spec.mean_return.to_string();
    j["stddev_return"] = s.spec.stddev_return.to_string();
    j["seed"] = s.spec.seed;
  } else {
    j["stock_share"] = s.spec.stock_share.to_string();
    j["history_first_year"] = s.history_first_year;
    j["history_last_year"] = s.history_last_year;
    if (bootstrap) j["seed"] = s.spec.seed;
  }
  return j;
}

json search_run_json(const SearchRun& r) {
  json alike = json::array();
  for (const auto& s : r.alike) alike.push_back(s.label());
  return {{"strategy", r.strategy.label()}, {"alike", alike},      {"value", cents(r.value)},
          {"tax", cents(r.tax)},            {"unfunded", cents(r.unfunded)}, {"roth_years", r.roth_years}};
}

json search_json(const SearchResult& s) {
  json runs = json::array();
  for (const auto& r : s.runs) runs.push_back(search_run_json(r));
  return {{"after_tax", s.after_tax},
          {"combinations", s.combinations},
          {"runs", runs},
          {"as_written", search_run_json(s.as_written)},
          {"as_written_rank", s.as_written_rank}};
}

json claiming_runs_json(const ClaimingResult& result) {
  json runs = json::array();
  for (const auto& r : result.runs) {
    json ages = json::array();
    for (const auto& a : r.ages) ages.push_back(a.to_string());
    json value = json::array(), ss = json::array(), tax = json::array(), unfunded = json::array();
    for (std::size_t h = 0; h < result.horizons.size(); ++h) {
      value.push_back(cents(r.value[h]));
      ss.push_back(cents(r.social_security[h]));
      tax.push_back(cents(r.tax[h]));
      unfunded.push_back(cents(r.unfunded[h]));
    }
    runs.push_back({{"ages", ages}, {"value", value}, {"social_security", ss}, {"tax", tax}, {"unfunded", unfunded}});
  }
  return runs;
}

json claiming_json(const Plan& plan, const ReportClaiming& c) {
  json people = json::array();
  for (std::size_t i = 0; i < plan.people.size(); ++i) {
    const auto& p = plan.people[i];
    json ages = json::array();
    for (const auto& a : c.spec.ages.at(i)) ages.push_back(a.to_string());
    people.push_back({{"name", p.name},
                      {"pia", cents(*p.social_security_pia)},
                      {"full_retirement_age", c.result.full_retirement_ages.at(i).to_string()},
                      {"plan_age", p.social_security_claim_age->to_string()},
                      {"ages", ages}});
  }
  json out{{"people", people},
           {"horizons", c.result.horizons},
           {"after_tax", c.result.after_tax},
           {"runs", claiming_runs_json(c.result)},
           {"survivor", nullptr}};
  if (c.survivor) {
    // The same shape, so the page draws both the same way: the survivor's
    // own benefit in the rows, the survivor benefit in the columns.
    const SurvivorAges& s = *c.survivor;
    const auto texts = [](const std::vector<AgeYM>& ages) {
      json a = json::array();
      for (const auto& age : ages) a.push_back(age.to_string());
      return a;
    };
    const PlanPerson& p = plan.people.at(s.person);
    json axes = json::array();
    axes.push_back({{"name", "own benefit"},
                    {"plan_age", p.social_security_claim_age->to_string()},
                    {"ages", texts(s.own_ages)}});
    axes.push_back({{"name", "survivor benefit"}, {"plan_age", s.plan_age.to_string()}, {"ages", texts(s.survivor_ages)}});
    json other = nullptr;
    if (plan.people.size() == 2) {
      const PlanPerson& o = plan.people[1 - s.person];
      other = {{"name", o.name}, {"claim_age", o.social_security_claim_age->to_string()}};
    }
    out["survivor"] = {{"name", p.name},
                       {"other", other},
                       {"full_retirement_age", s.result.full_retirement_ages.at(1).to_string()},
                       {"people", axes},
                       {"horizons", s.result.horizons},
                       {"after_tax", s.result.after_tax},
                       {"runs", claiming_runs_json(s.result)}};
  }
  return out;
}

}  // namespace

json report_data(const std::vector<NamedPlan>& plans, const std::vector<PlanResult>& results,
                 const ReportStress* stress, const ReportClaiming* claiming, const std::optional<Decimal>& inflation,
                 const ReportSearch* search) {
  if (plans.empty() || plans.size() != results.size()) throw std::invalid_argument("report: one result per plan");
  json j{{"format", 1}, {"generator", std::string("RetireTier ") + kVersion}};
  json ps = json::array();
  for (std::size_t i = 0; i < plans.size(); ++i) ps.push_back(plan_json(plans[i], results[i]));
  j["plans"] = ps;
  j["stress"] = stress ? stress_json(*stress) : json(nullptr);
  j["claiming"] = claiming ? claiming_json(plans[0].plan, *claiming) : json(nullptr);
  j["search"] = search ? search_json(search->result) : json(nullptr);
  j["real"] = nullptr;
  if (inflation && !inflation->is_zero()) {
    json real_plans = json::array();
    for (std::size_t i = 0; i < plans.size(); ++i) {
      real_plans.push_back(plan_json(plans[i], to_start_year_dollars(plans[i].plan, results[i], *inflation)));
    }
    json real_claiming = nullptr;
    if (claiming && claiming->real_result) {
      real_claiming = claiming_json(plans[0].plan, ReportClaiming{claiming->spec, *claiming->real_result, std::nullopt,
                                                                  claiming->real_survivor, std::nullopt});
    }
    j["real"] = {{"inflation", inflation->to_string()},
                 {"start_year", plans[0].plan.start_year},
                 {"plans", real_plans},
                 {"claiming", real_claiming},
                 {"search", search && search->real_result ? search_json(*search->real_result) : json(nullptr)}};
  }
  return j;
}

nlohmann::json plan_result_json(const NamedPlan& plan, const PlanResult& result) { return plan_json(plan, result); }

std::string report_html(const json& data) {
  // '<' only appears inside JSON strings, where < means the same thing.
  std::string text;
  for (char c : data.dump()) {
    if (c == '<') {
      text += "\\u003c";
    } else {
      text += c;
    }
  }
  const std::string_view page(detail::kReportTemplate, sizeof(detail::kReportTemplate) - 1);
  constexpr std::string_view marker = "\"__RETIRETIER_DATA__\"";
  const auto at = page.find(marker);
  if (at == std::string_view::npos || page.find(marker, at + 1) != std::string_view::npos) {
    throw std::logic_error("report template: data marker missing or repeated");
  }
  std::string out;
  out.reserve(page.size() + text.size());
  out.append(page.substr(0, at));
  out.append(text);
  out.append(page.substr(at + marker.size()));
  return out;
}

}  // namespace retiretier
