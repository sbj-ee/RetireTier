// retiretier-cli: small developer tool for the 0.1.0 engine scaffold.
//   retiretier-cli --version
//   retiretier-cli validate <rules.json>...
//   retiretier-cli tax <rules.json> <single|mfj|mfs|hoh|qss> <taxable-income>
//   retiretier-cli resolve <rules-dir> <jurisdiction> <year> [--cpi-u R] [--chained-cpi-u R]
//                        [--part-b R] [--awi R]
//     Shows the rules for any year: a published file, or a projection from
//     the latest published year (rates are annual, e.g. 0.025; default 0).
//   retiretier-cli household <rules-dir> <household.json> [same rate flags as resolve]
//                          [--wi-exclude-conversions]
//     Federal and Wisconsin tax for one household year, every step from
//     income to tax, plus the rules used. See tests/golden/household/example-household.json.
//   retiretier-cli plan <rules-dir> <plan.json>
//     Runs a multi-year plan (RMDs, Social Security, Roth conversions,
//     federal and state tax, IRMAA, balances) and prints a row per year.
//     Format: docs/plan-format.md.
//   retiretier-cli compare <rules-dir> <plan.json>
//     Runs the plan and each of its "variants" and prints one row per plan:
//     total taxes, unfunded spending, ending balances and after-tax value.
// "tax" uses the rate schedule for the rules file's own jurisdiction
// (federal or Wisconsin). Negative taxable income is an error.
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/federal_tax.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/wisconsin_tax.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/rules.hpp"
#include "retiretier/version.hpp"

namespace {
int usage() {
  std::cerr << "usage:\n"
               "  retiretier-cli --version\n"
               "  retiretier-cli validate <rules.json>...\n"
               "  retiretier-cli tax <rules.json> <single|mfj|mfs|hoh|qss> <taxable-income>\n"
               "  retiretier-cli resolve <rules-dir> <jurisdiction> <year> [--cpi-u R] [--chained-cpi-u R]\n"
               "                       [--part-b R] [--awi R]\n"
               "  retiretier-cli household <rules-dir> <household.json> [rate flags as for resolve]\n"
               "                         [--wi-exclude-conversions]\n"
               "  retiretier-cli plan <rules-dir> <plan.json>\n"
               "  retiretier-cli compare <rules-dir> <plan.json>\n";
  return 2;
}

// Reads --cpi-u / --chained-cpi-u / --part-b / --awi pairs from args[first..].
// Returns false on an unknown flag or a missing value.
bool parse_assumptions(const std::vector<std::string>& args, std::size_t first, retiretier::ProjectionAssumptions& a) {
  if ((args.size() - first) % 2 != 0) return false;
  for (std::size_t i = first; i < args.size(); i += 2) {
    const auto rate = retiretier::Decimal::parse(args[i + 1]);
    if (args[i] == "--cpi-u") {
      a.cpi_u = rate;
    } else if (args[i] == "--chained-cpi-u") {
      a.chained_cpi_u = rate;
    } else if (args[i] == "--part-b") {
      a.part_b_premium = rate;
    } else if (args[i] == "--awi") {
      a.awi = rate;
    } else {
      return false;
    }
  }
  return true;
}

retiretier::HouseholdYear read_household(const std::string& path) {
  using nlohmann::json;
  std::ifstream in(path);
  if (!in) throw std::runtime_error("cannot open " + path);
  const json j = json::parse(in);
  const auto money = [](const json& v) { return retiretier::Money::parse(v.get<std::string>()); };
  const auto filer = [](const json& f) {
    return retiretier::Filer{retiretier::Date::parse(f.at("birth_date").get<std::string>()), f.value("blind", false)};
  };
  retiretier::HouseholdYear h;
  h.tax_year = j.at("tax_year").get<int>();
  h.filing = retiretier::Filing{retiretier::parse_filing_status(j.at("filing_status").get<std::string>()),
                              j.value("lived_with_spouse", false)};
  h.primary = filer(j.at("primary"));
  if (j.contains("spouse")) h.spouse = filer(j["spouse"]);
  if (j.contains("itemized_deductions")) h.itemized_deductions = money(j["itemized_deductions"]);
  const std::map<std::string, retiretier::Money retiretier::HouseholdIncome::*> slots{
      {"wages", &retiretier::HouseholdIncome::wages},
      {"taxable_interest", &retiretier::HouseholdIncome::taxable_interest},
      {"us_government_interest", &retiretier::HouseholdIncome::us_government_interest},
      {"tax_exempt_interest", &retiretier::HouseholdIncome::tax_exempt_interest},
      {"tax_exempt_interest_wi_exempt", &retiretier::HouseholdIncome::tax_exempt_interest_wi_exempt},
      {"pensions_annuities", &retiretier::HouseholdIncome::pensions_annuities},
      {"ira_distributions", &retiretier::HouseholdIncome::ira_distributions},
      {"qualified_charitable_distributions", &retiretier::HouseholdIncome::qualified_charitable_distributions},
      {"roth_conversions", &retiretier::HouseholdIncome::roth_conversions},
      {"other_ordinary_income", &retiretier::HouseholdIncome::other_ordinary_income},
      {"ordinary_dividends", &retiretier::HouseholdIncome::ordinary_dividends},
      {"qualified_dividends", &retiretier::HouseholdIncome::qualified_dividends},
      {"long_term_capital_gains", &retiretier::HouseholdIncome::long_term_capital_gains},
      {"short_term_capital_gains", &retiretier::HouseholdIncome::short_term_capital_gains},
      {"social_security_benefits", &retiretier::HouseholdIncome::social_security_benefits},
      {"adjustments", &retiretier::HouseholdIncome::adjustments}};
  const json income = j.value("income", json::object());
  for (const auto& [k, v] : income.items()) {
    const auto it = slots.find(k);
    if (it == slots.end()) throw std::invalid_argument("unknown income field '" + k + "'");
    h.income.*(it->second) = money(v);
  }
  return h;
}
}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  if (args.empty()) return usage();
  try {
    if (args[0] == "--version") {
      std::cout << "retiretier " << retiretier::kVersion << '\n';
      return 0;
    }
    if (args[0] == "validate" && args.size() >= 2) {
      int failures = 0;
      for (std::size_t i = 1; i < args.size(); ++i) {
        try {
          const auto rs = retiretier::RuleSet::load_file(args[i]);
          std::cout << "OK   " << args[i] << " (" << rs.jurisdiction() << ' ' << rs.tax_year() << ", "
                    << rs.status() << ", " << rs.rules().size() << " rules, " << rs.references().size()
                    << " references)\n";
        } catch (const retiretier::RulesError& e) {
          ++failures;
          std::cout << "FAIL " << e.what() << '\n';
        }
      }
      return failures == 0 ? 0 : 1;
    }
    if (args[0] == "resolve" && args.size() >= 4) {
      retiretier::ProjectionAssumptions a;
      if (!parse_assumptions(args, 4, a)) return usage();
      const auto rs = retiretier::resolve_rules(args[1], args[2], std::stoi(args[3]), a);
      std::cout << rs.jurisdiction() << ' ' << rs.tax_year() << ": " << rs.status();
      if (rs.projected_from()) std::cout << " from " << *rs.projected_from();
      std::cout << '\n';
      if (!rs.status_note().empty()) std::cout << "  " << rs.status_note() << '\n';
      for (const auto& [id, rule] : rs.rules()) {
        std::cout << "  " << id << " = "
                  << (rule.value.is_string() ? rule.value.get<std::string>() : std::string("<table>")) << " ("
                  << rule.kind << ")\n";
        if (!rule.method.empty()) std::cout << "      " << rule.method << '\n';
      }
      for (const auto& [id, why] : rs.omitted()) std::cout << "  " << id << ": omitted, " << why << '\n';
      return 0;
    }
    if (args[0] == "household" && args.size() >= 3) {
      std::vector<std::string> rest(args.begin(), args.end());
      retiretier::WisconsinOptions wi_options;
      const auto flag = std::find(rest.begin(), rest.end(), "--wi-exclude-conversions");
      if (flag != rest.end()) {
        wi_options.roth_conversions_qualify_for_retirement_subtraction = false;
        rest.erase(flag);
      }
      retiretier::ProjectionAssumptions a;
      if (!parse_assumptions(rest, 3, a)) return usage();
      const auto h = read_household(args[2]);
      const auto rs = retiretier::resolve_rules(args[1], "us-federal", h.tax_year, a);
      retiretier::Trace trace;
      const auto t = retiretier::federal_household_tax(retiretier::Rules{rs, trace}, h);
      const auto line = [](const char* label, retiretier::Money m) {
        std::cout << "  " << label << std::string(34 - std::string(label).size(), ' ') << m.to_string() << '\n';
      };
      std::cout << "federal " << h.tax_year << ' ' << retiretier::status_key(h.filing.status) << " (rules: "
                << rs.status();
      if (rs.projected_from()) std::cout << " from " << *rs.projected_from();
      std::cout << ")\n";
      line("income before Social Security", t.income_before_social_security);
      line("provisional income", t.provisional_income);
      line("taxable Social Security", t.taxable_social_security);
      line("AGI", t.agi);
      line(t.itemized ? "itemized deduction" : "standard deduction", t.deduction);
      line("senior deduction", t.senior_deduction);
      line("taxable income", t.taxable_income);
      if (t.preferential_income > retiretier::Money{}) {
        line("  ordinary taxable income", t.ordinary_taxable_income);
        line("  qual. dividends + LT gain at 0%", t.taxed_at_0);
        line("  at 15%", t.taxed_at_15);
        line("  at 20%", t.taxed_at_20);
      }
      line("federal income tax", t.federal_income_tax);
      if (t.net_investment_income > retiretier::Money{}) {
        line("net investment income", t.net_investment_income);
        line("net investment income tax", t.niit);
      }
      line("IRMAA MAGI (sets tier 2 years on)", t.irmaa_magi);

      const auto wi_rules = retiretier::resolve_rules(args[1], "us-wi", h.tax_year, a);
      const auto w = retiretier::wisconsin_household_tax(retiretier::Rules{wi_rules, trace}, h, t, wi_options);
      std::cout << "wisconsin " << h.tax_year << " (rules: " << wi_rules.status();
      if (wi_rules.projected_from()) std::cout << " from " << *wi_rules.projected_from();
      std::cout << ")\n";
      line("federal AGI", w.federal_agi);
      line("+ state/municipal interest", w.addition_state_municipal_interest);
      line("- taxable Social Security", w.subtraction_social_security);
      line("- U.S. government interest", w.subtraction_us_government_interest);
      if (w.subtraction_capital_gain > retiretier::Money{}) line("- 30% of long-term gain", w.subtraction_capital_gain);
      line("- retirement subtraction (67+)", w.subtraction_retirement);
      line("Wisconsin income", w.wisconsin_income);
      line("standard deduction", w.standard_deduction);
      line("exemptions", w.exemptions);
      line("taxable income", w.taxable_income);
      line("Wisconsin tax (before credits)", w.tax);
      if (w.credits_barred) std::cout << "  note: the 67+ subtraction bars all Wisconsin credits this year\n";
      if (w.roth_conversions_counted) {
        std::cout << "  note: Roth conversions counted toward the 67+ subtraction (plain reading of\n"
                     "        s. 71.05(6)(b)54m.; --wi-exclude-conversions for the conservative reading)\n";
      }
      line("total federal + Wisconsin", t.total_federal_tax() + w.tax);
      for (const auto& use : trace.uses()) {
        std::cout << "  used " << use.rule_id << " (" << use.kind << ", " << use.jurisdiction << ' ' << use.rules_tax_year
                  << (use.stale ? ", STALE" : "") << ")\n";
        if (!use.method.empty()) std::cout << "      " << use.method << '\n';
      }
      return 0;
    }
    if ((args[0] == "plan" || args[0] == "compare") && args.size() == 3) {
      std::ifstream in(args[2]);
      if (!in) throw std::runtime_error("cannot open " + args[2]);
      const auto doc = nlohmann::json::parse(in);
      const auto cell = [](retiretier::Money m) {
        // Whole dollars keep the table narrow; every figure is exact to the cent underneath.
        const std::int64_t c = m.cents();
        const std::int64_t d = (c >= 0 ? c + 50 : c - 50) / 100;
        std::cout << std::setw(10) << d << ' ';
      };
      if (args[0] == "compare") {
        const auto plans = retiretier::plans_from_json(doc);
        std::size_t width = 8;
        for (const auto& np : plans) width = std::max(width, np.name.size());
        std::cout << "compare " << plans[0].plan.start_year << "-" << plans[0].plan.end_year << "  (whole dollars)\n";
        std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << "plan" << std::right
                  << "    federal      state      IRMAA  total tax   unfunded  trad. end   Roth end   cash end  brokerage  after tax\n";
        bool unknown = false;
        bool no_rate = false;
        for (const auto& np : plans) {
          const auto r = retiretier::run_plan(np.plan, args[1]);
          std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << np.name << std::right << ' ';
          for (auto m : {r.total_federal, r.total_state, r.total_irmaa, r.total, r.total_unfunded, r.ending_traditional,
                         r.ending_roth, r.ending_cash, r.ending_brokerage}) {
            cell(m);
          }
          if (r.ending_after_tax) {
            cell(*r.ending_after_tax);
          } else {
            std::cout << std::setw(10) << "-";
            no_rate = true;
          }
          if (r.irmaa_unknown) std::cout << "  IRMAA partly unknown";
          unknown = unknown || r.irmaa_unknown;
          std::cout << '\n';
        }
        if (!plans[0].plan.spending) {
          std::cout << "  note: without spending, taxes are not paid from the accounts, so ending balances\n"
                       "        do not reflect them; add spending (\"0\" is fine) for a fair comparison\n";
        }
        if (no_rate) std::cout << "  note: set ending_traditional_tax_rate to value traditional money after tax\n";
        if (plans[0].plan.brokerage) {
          std::cout << "  note: after tax counts unrealized brokerage gain at ending_capital_gains_tax_rate (default 0:\n"
                       "        heirs get a step-up in basis)\n";
        }
        if (unknown) std::cout << "  note: totals leave out IRMAA for years with no MAGI on record\n";
        return 0;
      }
      const auto plan = retiretier::plan_from_json(doc);
      const auto r = retiretier::run_plan(plan, args[1]);
      const bool cash_flow = plan.spending.has_value();
      std::cout << "plan " << plan.start_year << "-" << plan.end_year << ' ' << retiretier::status_key(plan.filing.status)
                << (plan.state ? " + " + *plan.state : std::string()) << "  (whole dollars)\n";
      std::cout << "  year filing       RMDs       QCDs  withdrawn  converted    Soc.Sec        AGI    federal"
                   "      state      IRMAA  total tax";
      if (cash_flow) std::cout << "   spending   cash end   unfunded";
      const bool brokerage = plan.brokerage.has_value();
      if (brokerage) std::cout << "  dividends       sold    LT gain  brok. end";
      std::cout << "  trad. end   Roth end  rules\n";
      for (const auto& y : r.years) {
        retiretier::Money rmd, qcd, withdrawn, converted, ss, trad, roth;
        for (const auto& p : y.people) {
          rmd += p.rmd;
          qcd += p.qcd;
          withdrawn += p.withdrawal;
          converted += p.conversion;
          ss += p.social_security;
          trad += p.traditional_end;
          roth += p.roth_end;
        }
        std::cout << "  " << y.year << ' ' << std::left << std::setw(6) << retiretier::status_key(y.filing.status)
                  << std::right << ' ';
        for (auto m : {rmd, qcd, withdrawn, converted, ss, y.federal.agi, y.federal.total_federal_tax(),
                       y.state ? y.state->tax : retiretier::Money{}}) {
          cell(m);
        }
        if (y.irmaa_unknown) {
          std::cout << std::setw(10) << "unknown" << ' ';
        } else {
          cell(y.irmaa_surcharge);
        }
        cell(y.total_tax);
        if (cash_flow) {
          for (auto m : {y.spending, y.cash_end, y.unfunded}) cell(m);
        }
        if (brokerage) {
          for (auto m : {y.dividends, y.brokerage_sale, y.realized_gain, y.brokerage_end}) cell(m);
        }
        cell(trad);
        cell(roth);
        std::cout << ' ' << y.federal_rules;
        if (!y.ss_cola_published && y.year > plan.start_year) std::cout << ", assumed COLA";
        std::cout << '\n';
      }
      std::cout << "  totals: federal " << r.total_federal.to_string() << ", state " << r.total_state.to_string()
                << ", IRMAA " << r.total_irmaa.to_string() << ", all " << r.total.to_string() << '\n';
      std::cout << "  ending balances: traditional " << r.ending_traditional.to_string() << ", Roth "
                << r.ending_roth.to_string();
      if (cash_flow) std::cout << ", cash " << r.ending_cash.to_string();
      if (brokerage) {
        std::cout << ", brokerage " << r.ending_brokerage.to_string() << " (basis " << r.ending_brokerage_basis.to_string()
                  << ")";
      }
      std::cout << '\n';
      if (r.ending_after_tax) std::cout << "  ending value after tax: " << r.ending_after_tax->to_string() << '\n';
      if (cash_flow && r.total_unfunded > retiretier::Money{}) {
        std::cout << "  WARNING: " << r.total_unfunded.to_string() << " of spending and tax could not be funded\n";
      }
      if (!cash_flow) std::cout << "  note: no spending given, so taxes are reported, not paid from the accounts\n";
      if (r.irmaa_unknown) {
        std::cout << "  note: IRMAA is unknown where no MAGI is on record for the lookback year (add magi_history);\n"
                     "        the totals leave those years' IRMAA out\n";
      }
      if (r.any_projected_rules) {
        std::cout << "  note: some years use projected rules (" << plan.rules_growth.describe() << ")\n";
      }
      for (const auto& y : r.years) {
        if (y.conversion_stopped_by == "irmaa") {
          std::cout << "  " << y.year << ": conversion stopped at the IRMAA tier " << *plan.conversions.max_irmaa_tier
                    << " ceiling for " << y.year + 2 << " (MAGI " << y.irmaa_magi_cap->to_string() << ")\n";
        } else if (y.conversion_stopped_by == "bracket") {
          std::cout << "  " << y.year << ": conversion stopped at the top of the "
                    << y.conversion_limit_rate->to_string() << " federal bracket\n";
        } else if (y.conversion_stopped_by == "balance") {
          std::cout << "  " << y.year << ": converted the whole remaining traditional balance\n";
        }
        for (const auto& note : y.notes) std::cout << "  " << y.year << ": " << note << '\n';
      }
      return 0;
    }
    if (args[0] == "tax" && args.size() == 4) {
      const auto rs = retiretier::RuleSet::load_file(args[1]);
      const auto status = retiretier::parse_filing_status(args[2]);
      const auto income = retiretier::Money::parse(args[3]);
      if (income < retiretier::Money{}) {
        std::cerr << "error: taxable income must not be negative (got " << income.to_string() << ")\n";
        return 1;
      }
      retiretier::Trace trace;
      const auto tax = retiretier::income_tax(retiretier::Rules{rs, trace}, status, income);
      std::cout << "tax " << tax.to_string() << '\n';
      for (const auto& use : trace.uses()) {
        std::cout << "  used " << use.rule_id << " (" << use.kind << ", " << use.jurisdiction << ' '
                  << use.rules_tax_year << (use.stale ? ", STALE" : "") << ")\n";
        for (const auto& id : use.refs) {
          const auto& ref = rs.reference(id);
          std::cout << "    from " << ref.document_id << " (" << ref.locator << ") " << ref.url << '\n';
        }
      }
      return 0;
    }
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
  }
  return usage();
}
