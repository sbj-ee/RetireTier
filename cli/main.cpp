// retiretier-cli: the command-line tool.
//   retiretier-cli --version
//   retiretier-cli validate <rules.json>...
//   retiretier-cli tax <rules.json> <single|mfj|mfs|hoh|qss> <taxable-income>
//   retiretier-cli resolve <rules-dir> <jurisdiction> <year> [--cpi-u R] [--chained-cpi-u R]
//                        [--part-b R] [--awi R] [--part-d R]
//     Shows the rules for any year: a published file, or a projection from
//     the latest published year (rates are annual, e.g. 0.025; default 0).
//   retiretier-cli household <rules-dir> <household.json> [same rate flags as resolve]
//                          [--wi-exclude-conversions]
//     Federal and Wisconsin tax for one household year, every step from
//     income to tax, plus the rules used. See tests/golden/household/example-household.json.
//   retiretier-cli plan <rules-dir> <plan.json> [--real [--real-base-year YYYY]]
//                       [--per-person] [--json | --csv]
//     Runs a multi-year plan (RMDs, Social Security, Roth conversions,
//     federal and state tax, IRMAA, balances) and prints a row per year,
//     then MAGI and IRMAA by year. --json or --csv writes the results as
//     JSON or CSV instead. Format: docs/plan-format.md.
//   retiretier-cli compare <rules-dir> <plan.json> [--real [--real-base-year YYYY]]
//                       [--json | --csv]
//     Runs the plan and each of its "variants" and prints one row per plan:
//     total taxes, unfunded spending, ending balances and after-tax value.
//     With --real, every plan is shown in dollars of one base year (the
//     earliest start year, or --real-base-year).
//   retiretier-cli stress <rules-dir> <returns.json> <plan.json> --stocks S --inflation R
//                       [--fees F] [--bootstrap N] [--seed N] [--threads N] [--show RUN]
//     Runs the plan and its variants on historical return sequences
//     (data/returns/us-annual.json): every window of the plan's length, or
//     N bootstrap samples. S is the stock share (the rest 10-year
//     Treasuries); R the inflation assumed, or "historical" for each
//     year's own inflation. --show prints the year-by-year
//     tables for one run ("1966-1995" or "#17"). See docs/stress-test.md.
// "tax" uses the rate schedule for the rules file's own jurisdiction
// (federal or Wisconsin). Negative taxable income is an error.
#include <ctime>
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "retiretier/best_plan_report.hpp"
#include "retiretier/claiming.hpp"
#include "retiretier/real_dollars.hpp"
#include "retiretier/strategy_search.hpp"
#include "retiretier/federal_tax.hpp"
#include "retiretier/household_tax.hpp"
#include "retiretier/household_taxes.hpp"
#include "retiretier/plan.hpp"
#include "retiretier/plan_comparison.hpp"
#include "retiretier/citations.hpp"
#include "retiretier/state_tax.hpp"
#include "retiretier/wisconsin_tax.hpp"
#include "retiretier/projection.hpp"
#include "retiretier/report.hpp"
#include "retiretier/heir_estate.hpp"
#include "retiretier/stress.hpp"
#include "retiretier/rules.hpp"
#include <cstdlib>
#ifndef _WIN32
#include <termios.h>
#include <unistd.h>
#endif

#include "retiretier/crypto.hpp"
#include "retiretier/keychain.hpp"
#include "retiretier/privacy.hpp"
#include "retiretier/version.hpp"

namespace {
// A stress-test flag shared by stress and report. False if it is not one.
bool stress_flag(const std::string& flag, const std::string& v, retiretier::StressSpec& spec, bool& have_stocks,
                 bool& have_inflation) {
  const auto count = [&](const std::string& what) {
    std::size_t used = 0;
    const unsigned long long n = std::stoull(v, &used);
    if (used != v.size()) throw std::invalid_argument(what + ": a whole number");
    return n;
  };
  if (flag == "--stocks") {
    spec.stock_share = retiretier::Decimal::parse(v);
    have_stocks = true;
  } else if (flag == "--inflation") {
    if (v == "historical") {
      spec.historical_inflation = true;
    } else {
      spec.inflation = retiretier::Decimal::parse(v);
    }
    have_inflation = true;
  } else if (flag == "--bootstrap") {
    spec.method = retiretier::StressSpec::Method::Bootstrap;
    const auto n = count("--bootstrap");
    if (n < 1 || n > 100000) throw std::invalid_argument("--bootstrap: 1 to 100000 runs");
    spec.runs = static_cast<int>(n);
  } else if (flag == "--parametric" || flag == "--trials") {
    spec.method = retiretier::StressSpec::Method::Parametric;
    const auto n = count(flag);
    if (n < 1 || n > 100000) throw std::invalid_argument(flag + ": 1 to 100000 trials");
    spec.runs = static_cast<int>(n);
  } else if (flag == "--mean") {
    spec.mean_return = retiretier::Decimal::parse(v);
  } else if (flag == "--stddev") {
    spec.stddev_return = retiretier::Decimal::parse(v);
  } else if (flag == "--fees") {
    spec.fee = retiretier::Decimal::parse(v);
  } else if (flag == "--seed") {
    spec.seed = count("--seed");
  } else if (flag == "--threads") {
    spec.threads = static_cast<unsigned>(std::min<unsigned long long>(count("--threads"), 1024));
  } else {
    return false;
  }
  return true;
}

struct PassphraseSource {
  std::optional<std::string> file;
  std::optional<std::string> env;
  bool use_keychain = false;
};

void strip_line_ending(std::string& s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
}

retiretier::SecureBuffer read_passphrase_from_file(const std::string& path) {
  std::string line;
  if (path == "-") {
    if (!std::getline(std::cin, line)) {
      throw std::runtime_error("failed reading passphrase from stdin");
    }
  } else {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open passphrase file: " + path);
    if (!std::getline(in, line)) {
      throw std::runtime_error("passphrase file is empty: " + path);
    }
  }
  strip_line_ending(line);
  retiretier::SecureBuffer buf = retiretier::SecureBuffer::take_string(line);
  if (buf.empty()) throw std::runtime_error("passphrase must not be empty");
  return buf;
}

retiretier::SecureBuffer read_passphrase_from_env(const std::string& var_name) {
  const char* val = std::getenv(var_name.c_str());
  if (val == nullptr || val[0] == '\0') {
    throw std::runtime_error("environment variable is unset or empty: " + var_name);
  }
  return retiretier::SecureBuffer::from_string(val);
}

retiretier::SecureBuffer prompt_passphrase_tty(const std::string& prompt) {
#ifndef _WIN32
  if (::isatty(STDIN_FILENO) == 0) {
    throw std::runtime_error(
        "encrypted plan requires a passphrase; pass --passphrase-file <path> or --passphrase-env <VAR>");
  }
  struct EchoGuard {
    termios old{};
    bool active = false;
    EchoGuard() {
      if (::tcgetattr(STDIN_FILENO, &old) == 0) {
        termios no_echo = old;
        no_echo.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        if (::tcsetattr(STDIN_FILENO, TCSANOW, &no_echo) == 0) active = true;
      }
    }
    ~EchoGuard() {
      if (active) ::tcsetattr(STDIN_FILENO, TCSANOW, &old);
    }
  };
  std::cerr << prompt << std::flush;
  std::string line;
  {
    EchoGuard guard;
    if (!std::getline(std::cin, line)) {
      std::cerr << '\n';
      throw std::runtime_error("failed reading passphrase from terminal");
    }
  }
  std::cerr << '\n';
  strip_line_ending(line);
  retiretier::SecureBuffer buf = retiretier::SecureBuffer::take_string(line);
  if (buf.empty()) throw std::runtime_error("passphrase must not be empty");
  return buf;
#else
  (void)prompt;
  throw std::runtime_error("interactive passphrase prompt requires --passphrase-file or --passphrase-env");
#endif
}

retiretier::SecureBuffer resolve_passphrase(const PassphraseSource& src, const std::string& prompt, bool confirm) {
  if (src.file && src.env) {
    throw std::invalid_argument("use either --passphrase-file or --passphrase-env, not both");
  }
  if (src.file) return read_passphrase_from_file(*src.file);
  if (src.env) return read_passphrase_from_env(*src.env);
  retiretier::SecureBuffer first = prompt_passphrase_tty(prompt);
  if (confirm) {
    retiretier::SecureBuffer second = prompt_passphrase_tty("Confirm passphrase: ");
    if (!first.equals(second)) {
      first.clear();
      second.clear();
      throw std::runtime_error("passphrases do not match");
    }
    second.clear();
  }
  return first;
}

retiretier::KdfProfile parse_kdf_profile(const std::string& name) {
  if (name == "moderate") return retiretier::KdfProfile::Moderate;
  if (name == "interactive") return retiretier::KdfProfile::Interactive;
  throw std::invalid_argument("--kdf must be moderate or interactive (got '" + name + "')");
}

retiretier::SecureBuffer resolve_plan_passphrase(const PassphraseSource& src, const std::string& plan_path,
                                                 const std::string& prompt, bool confirm) {
  if (src.use_keychain && !src.file && !src.env) {
    auto store = retiretier::create_os_keychain_store();
    if (!store->is_available()) {
      throw std::runtime_error("OS keychain is not available (" + store->backend_name() +
                               "); pass --passphrase-file or --passphrase-env instead");
    }
    auto lookup = retiretier::retrieve_plan_passphrase(*store, plan_path);
    if (lookup.ok()) {
      return std::move(*lookup.secret);
    }
    throw std::runtime_error("OS keychain lookup failed: " + lookup.message);
  }
  return resolve_passphrase(src, prompt, confirm);
}

nlohmann::json load_plan_doc(const std::string& path, const PassphraseSource& pass_source,
                             bool* was_encrypted_out = nullptr,
                             const std::string& prompt = "Enter plan passphrase: ") {
  const bool encrypted = retiretier::is_encrypted_plan_file(path);
  bool was_encrypted = false;
  if (!encrypted) {
    if (was_encrypted_out) *was_encrypted_out = false;
    retiretier::SecureBuffer text = retiretier::read_plan_file(path, nullptr, &was_encrypted);
    nlohmann::json doc = retiretier::parse_plan_json(text, false);
    text.clear();
    return doc;
  }
  retiretier::SecureBuffer pass = resolve_plan_passphrase(pass_source, path, prompt, false);
  retiretier::SecureBuffer text = retiretier::read_plan_file(path, &pass, &was_encrypted);
  pass.clear();
  if (was_encrypted_out) *was_encrypted_out = was_encrypted;
  nlohmann::json doc = retiretier::parse_plan_json(text, true);
  text.clear();
  return doc;
}

void extract_passphrase_flags(std::vector<std::string>& args, PassphraseSource& src) {
  std::vector<std::string> kept;
  kept.reserve(args.size());
  for (std::size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "--passphrase-file") {
      if (i + 1 >= args.size()) throw std::invalid_argument("--passphrase-file requires a path");
      src.file = args[++i];
    } else if (args[i] == "--passphrase-env") {
      if (i + 1 >= args.size()) throw std::invalid_argument("--passphrase-env requires a variable name");
      src.env = args[++i];
    } else if (args[i] == "--use-keychain") {
      src.use_keychain = true;
    } else {
      kept.push_back(std::move(args[i]));
    }
  }
  args = std::move(kept);
}

int usage() {
  std::cerr << "usage:\n"
               "  retiretier-cli --version\n"
               "  retiretier-cli validate <rules.json>...\n"
               "  retiretier-cli tax <rules.json> <single|mfj|mfs|hoh|qss> <taxable-income>\n"
               "  retiretier-cli resolve <rules-dir> <jurisdiction> <year> [--cpi-u R] [--chained-cpi-u R]\n"
               "                       [--part-b R] [--awi R] [--part-d R]\n"
               "  retiretier-cli household <rules-dir> <household.json> [rate flags as for resolve]\n"
               "                         [--wi-exclude-conversions]\n"
               "  retiretier-cli plan <rules-dir> <plan.json> [--real [--real-base-year YYYY]]\n"
               "                      [--per-person] [--json | --csv]\n"
               "  retiretier-cli compare <rules-dir> <plan.json> [--real [--real-base-year YYYY]]\n"
               "                      [--json | --csv]\n"
               "  retiretier-cli compare <rules-dir> <plan.json> <other.json>... [--variants] [--json | --csv]\n"
               "    Two files or more: over the years they share, in dollars of one year when every plan\n"
               "    sets inflation, with where they differ. --variants: each file's variants too.\n"
               "    --real: start-year dollars (compare: dollars of the earliest start year).\n"
               "    --real-base-year YYYY: dollars of that year instead; implies --real.\n"
               "    --json / --csv: machine-readable output (money in cents in JSON).\n"
               "    --heir-rate R: the heir's marginal tax rate for the after-tax estate to heirs\n"
               "                   (plan and compare), e.g. 0.32; overrides heir_marginal_rate.\n"
               "  retiretier-cli stress <rules-dir> <returns.json> <plan.json> --stocks S --inflation R\n"
               "                      [--fees F] [--bootstrap N] [--seed N] [--threads N] [--show RUN] [--json]\n"
               "    --inflation historical: each year's own inflation and nominal returns.\n"
               "  retiretier-cli monte-carlo <rules-dir> <plan.json> [--trials N] [--seed N]\n"
               "                           [--mean R] [--stddev SD] [--inflation R] [--threads N] [--json]\n"
               "  retiretier-cli claiming <rules-dir> <plan.json> [--ages A,B,...] [--horizons Y,Y,...]\n"
               "                        [--survivor-ages A,B,...]\n"
               "                        [--threads N] [--real]\n"
               "  retiretier-cli best <rules-dir> <plan.json> [-o <summary.html>] [--returns <returns.json> --stocks 0.6 [--fees F]] [--try-all N] [--threads N] [--nominal]\n"
               "    Social Security ages, conversions and withdrawals searched together; -o writes a\n"
               "    summary to go over with an accountant.\n"
               "  retiretier-cli search <rules-dir> <plan.json> [--fill-rates none,0.12,...] [--irmaa none,0,...]\n"
               "                      [--aca none,400] [--limit-withdrawals no,yes]\n"
               "                      [--orders brokerage_first,traditional_first]\n"
               "                      [--windows plan,ss,medicare,rmd,after-marketplace,YYYY-YYYY]\n"
               "                      [--top N] [--threads N] [--nominal]\n"
               "  retiretier-cli report <rules-dir> <plan.json> -o <report.html>\n"
               "                      [--returns <returns.json> --stocks S --inflation R\n"
               "                       [--fees F] [--bootstrap N] [--seed N] [--threads N]]\n"
               "                      [--parametric N [--mean R] [--stddev SD] [--seed N] [--inflation R]]\n"
               "                      [--claiming all|A,B,... [--claiming-horizons Y,Y,...]]\n"
               "                      [--search [--fill-rates ...] [--irmaa ...] [--aca ...]\n"
               "                       [--limit-withdrawals ...] [--orders ...] [--windows ...]]\n"
               "  retiretier-cli encrypt <plan.json> (-o <out.rtplan> | --in-place)\n"
               "                         [--kdf moderate|interactive]\n"
               "                         [--passphrase-file <path> | --passphrase-env <VAR>]\n"
               "  retiretier-cli decrypt <plan.rtplan> (-o <out.json> | --in-place)\n"
               "                         [--passphrase-file <path> | --passphrase-env <VAR>]\n"
               "  retiretier-cli passwd <plan.rtplan> [--kdf moderate|interactive]\n"
               "                        [--passphrase-file <path> | --passphrase-env <VAR>]\n"
               "                        [--new-passphrase-file <path> | --new-passphrase-env <VAR>]\n"
               "  retiretier-cli backup <plan.json|plan.rtplan> -o <backup.rtplan> [--kdf moderate|interactive]\n"
               "                        [--passphrase-file <path> | --passphrase-env <VAR> | --use-keychain]\n"
               "                        [--backup-passphrase-file <path> | --backup-passphrase-env <VAR>]\n"
               "  retiretier-cli decrypt-export <export.enc> -o <out>\n"
               "                                [--passphrase-file <path> | --passphrase-env <VAR>]\n"
               "  retiretier-cli privacy-status [--json]\n"
               "  retiretier-cli keychain <status | store <plan.rtplan> | forget <plan.rtplan>>\n"
               "    Encrypted plans work with plan, compare, stress, claiming, search, report, and backup\n"
               "    using --passphrase-file <path>, --passphrase-env <VAR>, --use-keychain, or a TTY prompt.\n"
               "    report also accepts --encrypt-output, --encrypted-only, --export-passphrase-file/env, --kdf.\n";
  return 2;
}

// Reads --cpi-u / --chained-cpi-u / --part-b / --awi / --part-d pairs from args[first..].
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
    } else if (args[i] == "--part-d") {
      a.part_d_premium = rate;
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
      {"capital_loss_carryover_short", &retiretier::HouseholdIncome::capital_loss_carryover_short},
      {"capital_loss_carryover_long", &retiretier::HouseholdIncome::capital_loss_carryover_long},
      {"wi_capital_loss_carryover_short", &retiretier::HouseholdIncome::wi_capital_loss_carryover_short},
      {"wi_capital_loss_carryover_long", &retiretier::HouseholdIncome::wi_capital_loss_carryover_long},
      {"social_security_benefits", &retiretier::HouseholdIncome::social_security_benefits},
      {"roth_distributions", &retiretier::HouseholdIncome::roth_distributions},
      {"adjustments", &retiretier::HouseholdIncome::adjustments}};
  const json income = j.value("income", json::object());
  for (const auto& [k, v] : income.items()) {
    const auto it = slots.find(k);
    if (it == slots.end()) throw std::invalid_argument("unknown income field '" + k + "'");
    h.income.*(it->second) = money(v);
  }
  // Deductible expenses (see DeductibleExpenses); the state income tax is
  // the Wisconsin tax figured here.
  using Expenses = retiretier::DeductibleExpenses;
  const std::map<std::string, retiretier::Money Expenses::*> expense_slots{
      {"medical_expenses", &Expenses::medical_expenses},
      {"property_tax", &Expenses::property_tax},
      {"mortgage_interest", &Expenses::mortgage_interest},
      {"charitable_gifts", &Expenses::charitable_gifts}};
  const json deductions = j.value("deductions", json::object());
  // Gifts carried over from earlier years: amounts by contribution year,
  // oldest first.
  const auto carryover = [&](const std::string& k, const json& v) {
    if (!v.is_object()) throw std::invalid_argument("deductions." + k + ": amounts by contribution year");
    std::map<int, retiretier::Money> years;
    for (const auto& [y, amount] : v.items()) years[std::stoi(y)] = money(amount);
    std::vector<retiretier::CharitableCarryover> out;
    for (const auto& [y, amount] : years) out.push_back({y, amount});
    return out;
  };
  for (const auto& [k, v] : deductions.items()) {
    if (k == "charitable_carryover") {
      h.expenses.charitable_carryover = carryover(k, v);
      continue;
    }
    if (k == "wi_charitable_carryover") continue;  // below
    // Wisconsin's deductible mortgage interest, when its limits differ.
    if (k == "wi_mortgage_interest") {
      h.expenses.wi_mortgage_interest = money(v);
      continue;
    }
    // Medical care insurance premiums, as in a plan: medical expenses too.
    if (k == "medical_insurance_premiums") {
      h.expenses.medical_insurance = money(v);
      continue;
    }
    const auto it = expense_slots.find(k);
    if (it == expense_slots.end()) throw std::invalid_argument("unknown deductions field '" + k + "'");
    h.expenses.*(it->second) = money(v);
  }
  // Wisconsin's own carryover (its limits differ); not given: the federal.
  h.expenses.wi_charitable_carryover = deductions.contains("wi_charitable_carryover")
                                           ? carryover("wi_charitable_carryover", deductions["wi_charitable_carryover"])
                                           : h.expenses.charitable_carryover;
  // Wisconsin credit inputs: rent; and, in files written before
  // `deductions`, the expenses (interest_paid is mortgage_interest).
  const json credits = j.value("wisconsin_credits", json::object());
  for (const auto& [k, v] : credits.items()) {
    if (k == "rent_heat_included") {
      h.wi_credit_inputs.rent_heat_included = money(v);
      continue;
    }
    if (k == "rent_heat_not_included") {
      h.wi_credit_inputs.rent_heat_not_included = money(v);
      continue;
    }
    const std::string key = k == "interest_paid" ? "mortgage_interest" : k;
    const auto it = expense_slots.find(key);
    if (it == expense_slots.end()) throw std::invalid_argument("unknown wisconsin_credits field '" + k + "'");
    if (deductions.contains(key)) {
      throw std::invalid_argument("wisconsin_credits." + k + ": give it in deductions only");
    }
    h.expenses.*(it->second) = money(v);
  }
  h.expenses.medical_expenses += h.expenses.medical_insurance;
  return h;
}
// Whole dollars keep the tables narrow; every figure is exact to the cent underneath.
std::int64_t whole_dollars(retiretier::Money m) {
  const std::int64_t c = m.cents();
  return (c >= 0 ? c + 50 : c - 50) / 100;
}

void cell(retiretier::Money m) { std::cout << std::setw(10) << whole_dollars(m) << ' '; }

// A rate as a percentage with two decimals, e.g. "-12.34%".
std::string percent(const retiretier::Decimal& d) {
  const std::int64_t n = d.units() * 10000;  // rates are small: no overflow
  const std::int64_t den = d.denominator();
  const std::int64_t bp = (n >= 0 ? n + den / 2 : n - den / 2) / den;  // basis points, half away from zero
  const std::int64_t a = bp < 0 ? -bp : bp;
  const std::string frac = std::to_string(a % 100);
  return (bp < 0 ? "-" : "") + std::to_string(a / 100) + "." + (frac.size() < 2 ? "0" : "") + frac + "%";
}

// percent() without trailing zeros: "60%", "2.5%".
std::string short_percent(const retiretier::Decimal& d) {
  std::string p = percent(d);
  p.pop_back();  // '%'
  while (p.back() == '0') p.pop_back();
  if (p.back() == '.') p.pop_back();
  return p + "%";
}

// The stress report's line about fees; empty without any.
std::string fee_line(const retiretier::StressSpec& spec) {
  if (spec.fee.is_zero()) return {};
  return "  fees: " + short_percent(spec.fee) + " a year, taken from every return except cash's\n";
}

// part / whole as a percentage with one decimal, half up.
std::string share(std::size_t part, std::size_t whole) {
  const std::size_t tenths = (part * 2000 + whole) / (2 * whole);
  return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10) + "%";
}

// Comma-separated items.
std::vector<std::string> split_list(const std::string& s) {
  std::vector<std::string> out;
  std::size_t at = 0;
  while (at <= s.size()) {
    const std::size_t comma = s.find(',', at);
    out.push_back(s.substr(at, comma == std::string::npos ? std::string::npos : comma - at));
    if (comma == std::string::npos) break;
    at = comma + 1;
  }
  return out;
}

// Whole thousands of dollars with commas: 1234567.89 -> "1,235".
std::string thousands(retiretier::Money m) {
  const std::int64_t c = m.cents();
  const std::int64_t k = (c >= 0 ? c + 50000 : c - 50000) / 100000;
  std::string digits = std::to_string(k < 0 ? -k : k);
  for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(static_cast<std::size_t>(i), ",");
  return (k < 0 ? "-" : "") + digits;
}

// One of search's dimension flags into spec; false if `flag` is not one.
bool search_flag(const std::string& flag, const std::string& value, retiretier::SearchSpec& spec) {
  const auto opt_int = [&](const std::string& item) -> std::optional<int> {
    if (item == "none") return std::nullopt;
    std::size_t used = 0;
    const int n = std::stoi(item, &used);
    if (used != item.size()) throw std::invalid_argument(flag + ": whole numbers or none, e.g. none,0,1");
    return n;
  };
  if (flag == "--fill-rates") {
    for (const auto& r : split_list(value)) {
      spec.fill_rates.push_back(r == "none" ? std::nullopt : std::optional(retiretier::Decimal::parse(r)));
    }
  } else if (flag == "--irmaa") {
    for (const auto& t : split_list(value)) spec.irmaa_tiers.push_back(opt_int(t));
  } else if (flag == "--aca") {
    for (const auto& t : split_list(value)) spec.aca_percents.push_back(opt_int(t));
  } else if (flag == "--limit-withdrawals") {
    for (const auto& t : split_list(value)) {
      if (t != "no" && t != "yes") throw std::invalid_argument("--limit-withdrawals: no, yes or no,yes");
      spec.limit_withdrawals.push_back(t == "yes");
    }
  } else if (flag == "--windows") {
    for (const auto& w : split_list(value)) spec.window_names.push_back(w);
  } else if (flag == "--orders") {
    for (const auto& t : split_list(value)) {
      if (t == "brokerage_first") {
        spec.withdrawal_orders.push_back(retiretier::WithdrawalOrder::BrokerageFirst);
      } else if (t == "traditional_first") {
        spec.withdrawal_orders.push_back(retiretier::WithdrawalOrder::TraditionalFirst);
      } else {
        throw std::invalid_argument("--orders: brokerage_first and/or traditional_first");
      }
    }
  } else {
    return false;
  }
  return true;
}

// A grid of runs per horizon: rows the first of `names`, columns the last
// (one row when there is one).
void print_claiming_grids(const std::vector<std::string>& names, const std::vector<retiretier::AgeYM>& plan_ages,
                          const std::vector<retiretier::AgeYM>& columns, const retiretier::ClaimingSpec& spec,
                          const retiretier::ClaimingResult& r, int start_year) {
  const bool two = names.size() == 2;
  const auto is_plan_choice = [&](const retiretier::ClaimingRun& run) {
    for (std::size_t i = 0; i < names.size(); ++i) {
      if (run.ages[i] != plan_ages[i]) return false;
    }
    return true;
  };
  const auto label = [&](const retiretier::ClaimingRun& run) {
    std::string s;
    for (std::size_t i = 0; i < names.size(); ++i) s += (i ? ", " : "") + names[i] + " " + run.ages[i].to_string();
    return s;
  };
  for (std::size_t h = 0; h < r.horizons.size(); ++h) {
    // A run that leaves spending unfunded counts the shortfall against its
    // value. Best: the highest among runs that fund every year (all if none do).
    const auto net = [&](const retiretier::ClaimingRun& run) { return run.value[h] - run.unfunded[h]; };
    std::optional<std::size_t> best, plan_run;
    bool any_funded = false;
    for (const auto& run : r.runs) any_funded = any_funded || run.unfunded[h] == retiretier::Money{};
    for (std::size_t k = 0; k < r.runs.size(); ++k) {
      const auto& run = r.runs[k];
      if (is_plan_choice(run)) plan_run = k;
      if (any_funded && run.unfunded[h] != retiretier::Money{}) continue;
      if (!best || net(run) > net(r.runs[*best])) best = k;
    }
    std::cout << "\n" << (r.after_tax ? "after-tax value" : "balances") << " at the end of " << r.horizons[h]
              << " (thousands of "
              << (spec.inflation ? std::to_string(start_year) + " dollars at " + percent(*spec.inflation) + " inflation"
                                 : std::string("dollars"))
              << ")";
    const std::size_t cols = columns.size();
    if (two) std::cout << "; rows " << names[0] << ", columns " << names[1];
    std::cout << "\n  " << std::string(10, ' ');
    for (const auto& a : columns) std::cout << std::setw(9) << a.to_string();
    std::cout << '\n';
    bool marked_unfunded = false;
    for (std::size_t row = 0; row < r.runs.size() / cols; ++row) {
      const auto& first = r.runs[row * cols];
      std::cout << "  " << std::left << std::setw(10)
                << (two ? names[0] + " " + first.ages[0].to_string() : names[0]) << std::right;
      for (std::size_t c = 0; c < cols; ++c) {
        const std::size_t k = row * cols + c;
        const auto& run = r.runs[k];
        char mark = ' ';
        if (run.unfunded[h] != retiretier::Money{}) {
          mark = '!';
          marked_unfunded = true;
        }
        if (plan_run && k == *plan_run) mark = '<';
        if (best && k == *best) mark = '*';
        std::cout << std::setw(8) << thousands(net(run)) << mark;
      }
      std::cout << '\n';
    }
    std::cout << "  * best   < the plan's choice";
    if (marked_unfunded) std::cout << "   ! leaves spending unfunded (shown less the shortfall)";
    std::cout << '\n';
    const auto describe = [&](const retiretier::ClaimingRun& run) {
      std::string s = "Social Security " + std::to_string(whole_dollars(run.social_security[h])) + ", tax " +
                      std::to_string(whole_dollars(run.tax[h]));
      if (run.unfunded[h] != retiretier::Money{}) s += ", unfunded " + std::to_string(whole_dollars(run.unfunded[h]));
      return s;
    };
    const auto& b = r.runs[*best];
    std::cout << "  best: " << label(b) << ": " << whole_dollars(net(b)) << " (" << describe(b) << ")\n";
    if (plan_run && *plan_run != *best) {
      const auto& p = r.runs[*plan_run];
      std::cout << "  the plan's choice: " << label(p) << ": " << whole_dollars(net(p)) << ", "
                << whole_dollars(net(b) - net(p)) << " less (" << describe(p) << ")\n";
    }
  }
}

// The claiming comparison, and for a survivor their own claiming age against
// the age they start the survivor benefit. For one person that grid has the
// other's row in it, so it stands alone.
void print_claiming(const retiretier::Plan& plan, const retiretier::ClaimingSpec& spec,
                    const retiretier::ClaimingResult& r, const std::optional<retiretier::SurvivorAges>& survivor,
                    const retiretier::Rules& rules) {
  const auto& people = plan.people;
  std::cout << "claiming ages compared: " << plan.start_year << "-" << plan.end_year << ", "
            << retiretier::status_key(plan.filing.status) << ", " << (people.size() == 1 && survivor ? survivor->result.runs.size() : r.runs.size()) << " combinations\n";
  for (const auto& p : people) {
    std::cout << "  " << p.name << ": born " << p.birth.to_string() << ", PIA " << p.social_security_pia->to_string()
              << " a month, full retirement age " << retiretier::full_retirement_age(rules, p.birth).to_string()
              << "; the plan claims at " << p.social_security_claim_age->to_string();
    if (p.retirement_date) std::cout << "; retires " << p.retirement_date->to_string();
    if (p.death_date) std::cout << "; dies " << p.death_date->to_string();
    if (p.late_spouse) std::cout << "; widowed " << p.late_spouse->death.to_string();
    std::cout << '\n';
  }
  if (people.size() == 2 || !survivor) {
    std::vector<std::string> names;
    std::vector<retiretier::AgeYM> plan_ages;
    for (const auto& p : people) {
      names.push_back(p.name);
      plan_ages.push_back(*p.social_security_claim_age);
    }
    print_claiming_grids(names, plan_ages, spec.ages.back(), spec, r, plan.start_year);
  }
  if (survivor) {
    const auto& p = people[survivor->person];
    std::cout << "\n" << p.name << "'s own benefit and survivor benefit: ";
    if (people.size() == 2) {
      const auto& other = people[1 - survivor->person];
      std::cout << survivor->result.runs.size() << " combinations, with " << other.name << " claiming at "
                << other.social_security_claim_age->to_string() << "; ";
    }
    std::cout << "survivor full retirement age " << survivor->result.full_retirement_ages[1].to_string()
              << "; the plan starts the survivor benefit at " << survivor->plan_age.to_string() << '\n';
    print_claiming_grids({"own", "survivor"}, {*p.social_security_claim_age, survivor->plan_age},
                         survivor->survivor_ages, spec, survivor->result, plan.start_year);
  }
  std::cout << "\nSocial Security and tax are totals to the end of each year, in "
            << (spec.inflation ? std::to_string(plan.start_year) + " dollars" : std::string("nominal dollars")) << ".\n";
}

// The best plan found: what to do, what it is worth, and other ways.
void print_best(const retiretier::Plan& plan, const retiretier::BestPlanSpec& spec, const retiretier::BestPlanResult& r,
                retiretier::RulesCache& rules) {
  using retiretier::dollar_text;
  std::cout << "best plan " << plan.start_year << "-" << plan.end_year << ": " << r.tried << " combinations tried"
            << (r.tried_all ? " (all)" : " (not all: the best found)") << ", "
            << (spec.inflation ? std::to_string(plan.start_year) + " dollars" : std::string("nominal dollars")) << '\n';
  for (const auto& caution : retiretier::best_plan_cautions(plan, r)) std::cout << "  note: " << caution << '\n';
  const auto figures = [&](const retiretier::BestPlanRun& run) {
    std::string s = dollar_text(run.measures.value) + " left after tax, " + dollar_text(run.measures.tax) + " lifetime tax";
    if (run.measures.unfunded != retiretier::Money{}) s += ", " + dollar_text(run.measures.unfunded) + " of spending not covered";
    return s;
  };
  std::cout << "\nthe plan as written: " << figures(r.as_written) << '\n';
  if (!r.improves) {
    std::cout << "nothing tried does better\n";
  } else {
    std::cout << "best:                " << figures(r.best) << '\n';
    for (const auto& step : retiretier::choice_steps(plan, r.best.choice, rules)) std::cout << "  - " << step << '\n';
    if (!r.parts.empty()) std::cout << "\nwhat each part is worth (less with that part as the plan has it)\n";
    for (const auto& p : r.parts) {
      std::cout << "  " << std::left << std::setw(22) << retiretier::part_name(p.what) << std::right << std::setw(12)
                << dollar_text(p.worth);
      if (p.unfunded != retiretier::Money{}) std::cout << "  and " << dollar_text(p.unfunded) << " of spending not covered";
      std::cout << '\n';
    }
  }
  std::cout << "\nif the plan ended sooner or later (after tax)\n  " << std::left << std::setw(22) << "end of" << std::right
            << std::setw(14) << "as written" << std::setw(14) << "best" << '\n';
  for (std::size_t k = 0; k < std::min(r.as_written.horizons.size(), r.best.horizons.size()); ++k) {
    std::cout << "  " << std::left << std::setw(22) << r.best.horizons[k].year << std::right << std::setw(14)
              << dollar_text(r.as_written.horizons[k].value) << std::setw(14) << dollar_text(r.best.horizons[k].value) << '\n';
  }
  for (const auto& a : r.alternatives) {
    std::cout << "\nanother way: " << figures(a) << "; what differs:\n";
    for (const auto& step : retiretier::different_steps(plan, a.choice, r.best.choice, rules)) std::cout << "  - " << step << '\n';
  }
}

// The year-by-year table for one plan run.
// --real: the plan's inflation, with a warning when it is zero.
retiretier::Decimal real_inflation(const retiretier::Plan& plan) {
  const retiretier::Decimal i = retiretier::plan_inflation(plan);
  if (i.is_zero()) {
    std::cerr << "warning: --real with no inflation (set \"inflation\" or rules_growth.cpi_u in the plan): "
                 "figures are nominal\n";
  }
  return i;
}

// "whole dollars", or "whole 2026 dollars at 2.50% inflation".
std::string units_label(int start_year, const std::optional<retiretier::Decimal>& inflation) {
  if (!inflation) return "whole dollars";
  return "whole " + std::to_string(start_year) + " dollars at " + percent(*inflation) + " inflation";
}

// The strategy search: the best `top` combinations and the plan as written.
void print_search(const retiretier::Plan& plan, const retiretier::SearchSpec& spec,
                  const retiretier::SearchResult& r, std::size_t top) {
  std::cout << "search " << plan.start_year << "-" << plan.end_year << ": " << r.combinations << " combinations, "
            << r.runs.size() << " different results  (" << units_label(plan.start_year, spec.inflation) << ")\n";
  const std::size_t shown = std::min(top, r.runs.size());
  std::size_t width = 8;
  for (std::size_t k = 0; k < shown; ++k) width = std::max(width, r.runs[k].strategy.label().size());
  std::cout << "  rank  " << std::left << std::setw(static_cast<int>(width)) << "strategy" << std::right
            << (r.after_tax ? "  after tax" : "   balances") << "     behind   lifetime tax   unfunded  Roth yrs\n";
  const retiretier::Money best = r.runs.front().value;
  const auto row = [&](const std::string& rank, const std::string& label, const retiretier::SearchRun& run) {
    std::cout << "  " << std::setw(4) << rank << "  " << std::left << std::setw(static_cast<int>(width)) << label
              << std::right << ' ';
    cell(run.value);
    cell(best - run.value);
    std::cout << "    ";
    cell(run.tax);
    cell(run.unfunded);
    std::cout << std::setw(8) << run.roth_years << '\n';
  };
  for (std::size_t k = 0; k < shown; ++k) {
    const auto& run = r.runs[k];
    row(std::to_string(k + 1), run.strategy.label(), run);
    if (!run.alike.empty()) {
      std::cout << "        " << (run.alike.size() == 1 ? "the same: " : "the same (" + std::to_string(run.alike.size()) + "): ");
      for (std::size_t i = 0; i < run.alike.size() && i < 2; ++i) {
        std::cout << (i ? "; " : "") << run.alike[i].label();
      }
      if (run.alike.size() > 2) std::cout << "; ...";
      std::cout << '\n';
    }
  }
  std::cout << "  the plan as written ranks " << r.as_written_rank << " of " << r.runs.size() << ":\n";
  row(std::to_string(r.as_written_rank), "as written", r.as_written);
  if (r.runs.front().unfunded != retiretier::Money{}) {
    std::cout << "  note: no combination funds every year; the ranking puts the least unfunded first\n";
  }
  if (!r.after_tax) {
    std::cout << "  note: without ending_traditional_tax_rate, traditional money counts in full; set it to compare\n"
                 "        after tax, or conversions look worse than they are\n";
  }
  std::cout << "  note: the best of a search is best only under the plan's assumptions (returns, inflation,\n"
               "        tax law); results close to the top are about as good. A stress test of the leaders\n"
               "        shows how they hold up.\n";
}

// The household's IRMAA tier in a year: the highest computed tier among the
// people. Empty when nobody's tier is known.
std::optional<int> year_irmaa_tier(const retiretier::PlanYear& y) {
  std::optional<int> tier;
  for (const auto& q : y.people) {
    if (q.irmaa.computed()) tier = std::max(tier.value_or(0), q.irmaa.year().tier);
  }
  return tier;
}

// The tax year whose MAGI set this year's tier, from the first person with a
// computed tier (two years back, or the year itself with Form SSA-44).
std::optional<int> year_irmaa_lookback(const retiretier::PlanYear& y) {
  for (const auto& q : y.people) {
    if (q.irmaa.computed()) return q.irmaa.year().lookback_tax_year;
  }
  return std::nullopt;
}

// The highest IRMAA tier any year reaches, and the first year it does.
// Years with no known tier are skipped.
std::optional<std::pair<int, int>> peak_irmaa_tier(const retiretier::PlanResult& r) {
  std::optional<std::pair<int, int>> peak;
  for (const auto& y : r.years) {
    const auto t = year_irmaa_tier(y);
    if (t && (!peak || *t > peak->first)) peak = std::make_pair(*t, y.year);
  }
  return peak;
}

// "2 (2031)", or "none known" when no year has a known tier.
std::string peak_tier_text(const retiretier::PlanResult& r) {
  const auto peak = peak_irmaa_tier(r);
  if (!peak) return "none known";
  return std::to_string(peak->first) + " (" + std::to_string(peak->second) + ")";
}

// MAGI and IRMAA by year, after the year-by-year table. MAGI is IRMAA MAGI
// (AGI + tax-exempt interest) for the year; the tier is the one charged that
// year, set by the MAGI of the lookback year.
void print_magi_irmaa(const retiretier::PlanResult& r, bool real) {
  std::cout << "  MAGI and IRMAA by year:\n";
  std::cout << "  year        MAGI  tier  lookback      IRMAA\n";
  for (const auto& y : r.years) {
    std::cout << "  " << y.year << ' ';
    cell(y.federal.irmaa_magi);
    const auto tier = year_irmaa_tier(y);
    std::cout << std::setw(5) << (tier ? std::to_string(*tier) : std::string(y.irmaa_unknown ? "unknown" : "-")) << ' ';
    const auto lookback = year_irmaa_lookback(y);
    std::cout << std::setw(9) << (lookback ? std::to_string(*lookback) : std::string("-")) << ' ';
    if (y.irmaa_unknown) {
      std::cout << std::setw(10) << "unknown" << ' ';
    } else {
      cell(y.irmaa_surcharge);
    }
    if (y.ssa44_override) std::cout << " Form SSA-44";
    std::cout << '\n';
  }
  if (real) {
    std::cout << "  note: MAGI is in the same dollars as the table; tiers follow nominal MAGI\n";
  }
}

// Output format chosen by --json / --csv.
enum class OutputFormat { Table, Json, Csv };

std::string money_text(retiretier::Money m) { return m.to_string(); }

// One CSV field, quoted as RFC 4180 when it needs it.
std::string csv_field(const std::string& s) {
  if (s.find_first_of(",\"\r\n") == std::string::npos) return s;
  std::string out = "\"";
  for (const char c : s) {
    if (c == '"') out += '"';
    out += c;
  }
  return out + '"';
}

void csv_row(const std::vector<std::string>& fields) {
  for (std::size_t i = 0; i < fields.size(); ++i) std::cout << (i ? "," : "") << csv_field(fields[i]);
  std::cout << "\r\n";
}

retiretier::Money traditional_end_of(const retiretier::PlanYear& y) {
  retiretier::Money m;
  for (const auto& q : y.people) m += q.traditional_end;
  return m;
}

retiretier::Money roth_end_of(const retiretier::PlanYear& y) {
  retiretier::Money m;
  for (const auto& q : y.people) m += q.roth_end;
  return m;
}

// plan --csv: a header and one row per year (with --per-person, one row per
// person per year, with that person's columns added).
void csv_plan(const retiretier::PlanResult& r, bool per_person) {
  std::vector<std::string> header{"year", "filing", "magi", "irmaa_tier", "irmaa_lookback_year", "irmaa",
                                  "irmaa_unknown", "federal_tax", "state_tax", "payroll_tax", "early_withdrawal_penalty", "total_tax",
                                  "spending", "unfunded", "traditional_end", "roth_end", "brokerage_end",
                                  "cash_end", "ending_wealth"};
  if (per_person) {
    for (const char* c : {"person", "age", "person_traditional_end", "person_roth_end"}) header.emplace_back(c);
  }
  csv_row(header);
  for (const auto& y : r.years) {
    const auto tier = year_irmaa_tier(y);
    const auto lookback = year_irmaa_lookback(y);
    const retiretier::Money trad = traditional_end_of(y);
    const retiretier::Money roth = roth_end_of(y);
    std::vector<std::string> row{std::to_string(y.year),
                                 retiretier::status_key(y.filing.status),
                                 money_text(y.federal.irmaa_magi),
                                 tier ? std::to_string(*tier) : std::string(),
                                 lookback ? std::to_string(*lookback) : std::string(),
                                 money_text(y.irmaa_surcharge),
                                 y.irmaa_unknown ? "true" : "false",
                                 money_text(y.federal.total_federal_tax()),
                                 money_text(y.state ? y.state->tax : retiretier::Money{}),
                                 money_text(y.payroll_tax),
                                 money_text(y.early_withdrawal_penalty),
                                 money_text(y.total_tax),
                                 money_text(y.spending),
                                 money_text(y.unfunded),
                                 money_text(trad),
                                 money_text(roth),
                                 money_text(y.brokerage_end),
                                 money_text(y.cash_end),
                                 money_text(trad + roth + y.brokerage_end + y.cash_end)};
    if (!per_person) {
      csv_row(row);
      continue;
    }
    for (const auto& q : y.people) {
      auto prow = row;
      prow.push_back(q.name);
      prow.push_back(std::to_string(q.age));
      prow.push_back(money_text(q.traditional_end));
      prow.push_back(money_text(q.roth_end));
      csv_row(prow);
    }
  }
}

// The after-tax estate to heirs, under the plan's ending balances.
void print_heir_estate(const retiretier::Plan& plan, const retiretier::PlanResult& r) {
  const auto h = retiretier::heir_estate(plan, r);
  const std::string rate = short_percent(h.heir_marginal_rate) + (h.heir_rate_is_default ? " default" : "");
  std::cout << "  after-tax estate to heirs: " << h.net_after_tax_estate.to_string() << " (gross ending "
            << h.gross_ending.to_string() << "; traditional " << h.traditional.to_string() << " less heir tax "
            << h.traditional_heir_tax.to_string() << " at " << rate;
  if (h.ird_deduction > retiretier::Money{}) {
    std::cout << " after deducting " << h.ird_deduction.to_string() << " of estate tax (IRC 691(c))";
  }
  if (h.estate_tax > retiretier::Money{}) std::cout << "; less estate tax " << h.estate_tax.to_string();
  if (h.charity > retiretier::Money{}) std::cout << "; less charity " << h.charity.to_string();
  std::cout << ")\n";
  if (h.estate_tax > retiretier::Money{} || h.charity > retiretier::Money{}) {
    std::cout << "    estate tax " << r.ending_estate_tax.to_string() << " and charity "
              << r.ending_estate_charity.to_string() << " on the whole estate of " << r.ending_estate.to_string()
              << "; the accounts' share is subtracted\n";
  }
  std::cout << "    Roth " << h.roth.to_string() << " and cash " << h.cash.to_string()
            << " pass tax-free; brokerage " << h.brokerage.to_string()
            << " at market value (step-up in basis removes " << h.brokerage_gain_stepped_up.to_string()
            << " of unrealized gain)\n";
  if (h.mortgage > retiretier::Money{}) {
    std::cout << "    note: mortgage still owed at the end " << h.mortgage.to_string()
              << " (not subtracted: the home's value is not modeled)\n";
  }
}

// compare: gross ending balances and the after-tax estate to heirs, with
// each plan's difference from the first (base) plan.
void print_heir_compare(const std::vector<retiretier::NamedPlan>& plans,
                        const std::vector<std::pair<std::string, retiretier::PlanResult>>& runs, std::size_t width) {
  std::cout << "  after-tax estate to heirs (SECURE 2.0 10-year rule):\n";
  std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << "plan" << std::right
            << "  heir rate  gross ending  vs base     heir tax estate tax  after-tax heirs  vs base\n";
  const auto base = retiretier::heir_estate(plans[0].plan, runs[0].second);
  for (std::size_t k = 0; k < runs.size(); ++k) {
    const auto h = retiretier::heir_estate(plans[k].plan, runs[k].second);
    std::string rate = short_percent(h.heir_marginal_rate) + (h.heir_rate_is_default ? "*" : "");
    std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << runs[k].first << std::right << ' '
              << std::setw(10) << rate << ' ';
    cell(h.gross_ending);
    cell(h.gross_ending - base.gross_ending);
    std::cout << ' ';
    cell(h.traditional_heir_tax);
    cell(h.estate_tax);
    std::cout << ' ';
    cell(h.net_after_tax_estate);
    cell(h.net_after_tax_estate - base.net_after_tax_estate);
    std::cout << '\n';
  }
  bool any_default = false, any_mortgage = false;
  for (std::size_t k = 0; k < runs.size(); ++k) {
    const auto h = retiretier::heir_estate(plans[k].plan, runs[k].second);
    any_default = any_default || h.heir_rate_is_default;
    any_mortgage = any_mortgage || h.mortgage > retiretier::Money{};
  }
  std::cout << "  note: heir tax is the ending traditional balance times the heir's marginal rate, as if taken out\n"
               "        within the 10 years (IRC 401(a)(9)(H)); Roth and cash pass tax-free, and brokerage gets a\n"
               "        step-up in basis (IRC 1014(a))";
  std::cout << '\n';
  if (any_mortgage) {
    std::cout << "  note: a mortgage still owed at the end is not subtracted (the home's value is not modeled)\n";
  }
  if (any_default) std::cout << "  note: * no heir_marginal_rate set, so 24% is assumed (set it, or use --heir-rate)\n";
}

// compare --csv: a header and one row per plan.
void csv_compare(const std::vector<std::pair<std::string, retiretier::PlanResult>>& runs) {
  csv_row({"plan", "start_year", "federal_tax", "state_tax", "irmaa", "peak_irmaa_tier", "irmaa_unknown",
           "payroll_tax", "early_withdrawal_penalty", "total_tax", "unfunded", "traditional_end", "roth_end", "brokerage_end", "cash_end",
           "ending_wealth", "ending_after_tax"});
  for (const auto& [name, r] : runs) {
    const auto peak = peak_irmaa_tier(r);
    const int start = r.years.empty() ? 0 : r.years.front().year;
    csv_row({name, std::to_string(start), money_text(r.total_federal), money_text(r.total_state),
             money_text(r.total_irmaa), peak ? std::to_string(peak->first) : std::string(),
             r.irmaa_unknown ? "true" : "false", money_text(r.total_payroll), money_text(r.total_early_withdrawal_penalty), money_text(r.total),
             money_text(r.total_unfunded), money_text(r.ending_traditional), money_text(r.ending_roth),
             money_text(r.ending_brokerage), money_text(r.ending_cash),
             money_text(r.ending_traditional + r.ending_roth + r.ending_brokerage + r.ending_cash),
             r.ending_after_tax ? money_text(*r.ending_after_tax) : std::string()});
  }
}

// The dollar metadata shared by --json output.
nlohmann::json dollars_json(const std::optional<retiretier::Decimal>& inflation, int base_year) {
  if (!inflation) return {{"real", false}, {"base_year", nullptr}, {"inflation", nullptr}};
  return {{"real", true}, {"base_year", base_year}, {"inflation", inflation->to_string()}};
}

// compare with two plan files or more: compare_plans, as the desktop app's
// Compare Plans shows it.
int compare_files(const std::string& rules_dir, const std::vector<std::string>& files, const std::vector<std::string>& flags,
                  const PassphraseSource& pass_source) {
  bool variants = false, as_json = false, as_csv = false;
  for (const auto& f : flags) {
    if (f == "--variants") {
      variants = true;
    } else if (f == "--json") {
      as_json = true;
    } else if (f == "--csv") {
      as_csv = true;
    } else if (f.starts_with("--real")) {
      throw std::invalid_argument("--real and --real-base-year are for one plan file; two or more are in dollars of the first "
                                  "year they share whenever every plan sets inflation");
    } else {
      throw std::invalid_argument("compare: " + f.substr(0, f.find(' ')) + " doesn't work with two plan files or more");
    }
  }
  if (as_json && as_csv) throw std::invalid_argument("--json and --csv cannot be used together");

  // Named after their files; by the path as given where two share a name.
  std::map<std::string, int> uses;
  const auto stem = [](const std::string& f) { return std::filesystem::path(f).stem().string(); };
  for (const auto& f : files) ++uses[stem(f)];
  retiretier::RulesCache rules(rules_dir);
  std::vector<retiretier::ComparedPlan> plans;
  std::set<std::string> warnings;
  for (const auto& f : files) {
    const std::string name = uses[stem(f)] > 1 ? f : stem(f);
    try {
      const auto all = retiretier::plans_from_json(load_plan_doc(f, pass_source, nullptr, "Enter the passphrase for " + f + ": "));
      for (std::size_t k = 0; k < (variants ? all.size() : 1); ++k) {
        const retiretier::Plan& p = all[k].plan;
        plans.push_back({k == 0 ? name : name + ": " + all[k].name, p, retiretier::run_plan(p, rules)});
        retiretier::RuleFreshnessOptions fresh;
        fresh.plan_start_year = p.start_year;
        fresh.plan_end_year = p.end_year;
        if (p.state) fresh.plan_state = *p.state;
        for (const auto& w : retiretier::assess_rule_freshness(rules_dir, fresh).warnings) warnings.insert(w.message);
      }
    } catch (const std::exception& e) {
      throw std::runtime_error(f + ": " + e.what());
    }
  }
  for (const auto& w : warnings) std::cerr << "warning: " << w << '\n';
  const retiretier::PlanComparison c = retiretier::compare_plans(plans);

  if (as_json) {
    nlohmann::json out{{"format", 1},
                       {"generator", std::string("RetireTier ") + retiretier::kVersion},
                       {"command", "compare"},
                       {"money_unit", "cents"},
                       {"first_year", c.first_year},
                       {"last_year", c.last_year},
                       {"real", c.real},
                       {"base_year", c.real ? nlohmann::json(c.first_year) : nlohmann::json(nullptr)},
                       {"after_tax", c.after_tax},
                       {"best", c.best ? nlohmann::json(plans[*c.best].label) : nlohmann::json(nullptr)},
                       {"summary", retiretier::comparison_summary(plans, c)},
                       {"cautions", c.cautions},
                       {"plans", nlohmann::json::array()},
                       {"results", nlohmann::json::array()},
                       {"inputs", nlohmann::json::array()}};
    for (const auto& p : plans) out["plans"].push_back(p.label);
    for (const auto& r : c.results) {
      auto amounts = nlohmann::json::array();
      for (const auto& m : r.amounts) amounts.push_back(m.cents());
      out["results"].push_back({{"label", r.label}, {"values", amounts}, {"differs", r.differs}});
    }
    for (const auto& r : c.inputs) out["inputs"].push_back({{"label", r.label}, {"values", r.cells}, {"differs", r.differs}});
    std::cout << out.dump(2) << '\n';
    return 0;
  }
  if (as_csv) {
    // No room for them in the table, and they change what it means.
    for (const auto& line : c.cautions) std::cerr << "note: " << line << '\n';
    std::vector<std::string> header{""};
    for (const auto& p : plans) header.push_back(p.label);
    csv_row(header);
    for (const auto* rows : {&c.results, &c.inputs}) {
      for (const auto& r : *rows) {
        std::vector<std::string> fields{r.label};
        if (r.amounts.empty()) fields.insert(fields.end(), r.cells.begin(), r.cells.end());
        for (const auto& m : r.amounts) fields.push_back(money_text(m));
        csv_row(fields);
      }
    }
    return 0;
  }

  std::cout << "compare " << plans.size() << " plans, " << c.first_year << "-" << c.last_year << "  ("
            << (c.real ? "whole " + std::to_string(c.first_year) + " dollars" : std::string("whole dollars of each year")) << ")\n\n";
  std::size_t label_width = 0;
  for (const auto& r : c.results) label_width = std::max(label_width, r.label.size());
  std::cout << "  " << std::string(label_width, ' ');
  for (const auto& p : plans) std::cout << "  " << std::setw(static_cast<int>(std::max<std::size_t>(12, p.label.size()))) << p.label;
  std::cout << '\n';
  for (const auto& r : c.results) {
    std::cout << "  " << std::left << std::setw(static_cast<int>(label_width)) << r.label << std::right;
    for (std::size_t i = 0; i < plans.size(); ++i) {
      std::cout << "  " << std::setw(static_cast<int>(std::max<std::size_t>(12, plans[i].label.size()))) << r.cells[i];
    }
    std::cout << '\n';
  }
  std::cout << "\n  " << retiretier::comparison_summary(plans, c) << '\n';
  for (const auto& line : c.cautions) std::cout << "  note: " << line << '\n';
  std::size_t name_width = 0;
  for (const auto& p : plans) name_width = std::max(name_width, p.label.size());
  std::cout << "\n  what differs\n";
  bool any = false;
  for (const auto& r : c.inputs) {
    if (!r.differs) continue;
    any = true;
    std::cout << "    " << r.label << '\n';
    for (std::size_t i = 0; i < plans.size(); ++i) {
      std::cout << "      " << std::left << std::setw(static_cast<int>(name_width)) << plans[i].label << std::right << "  " << r.cells[i] << '\n';
    }
  }
  if (!any) std::cout << "    nothing in the main choices and assumptions\n";
  std::cout << "\n  the same in every plan\n";
  for (const auto& r : c.inputs) {
    if (!r.differs) std::cout << "    " << r.label << ": " << r.cells.front() << '\n';
  }
  return 0;
}

void add_peak_tier(nlohmann::json& plan_json, const retiretier::PlanResult& r) {
  const auto peak = peak_irmaa_tier(r);
  plan_json["peak_irmaa_tier"] = peak ? nlohmann::json(peak->first) : nlohmann::json(nullptr);
  plan_json["peak_irmaa_tier_year"] = peak ? nlohmann::json(peak->second) : nlohmann::json(nullptr);
}

void print_plan(const retiretier::Plan& plan, const retiretier::PlanResult& r,
                const std::optional<retiretier::Decimal>& inflation = std::nullopt, bool per_person = false,
                std::optional<int> base_year = std::nullopt) {
  const int dollars_year = base_year.value_or(plan.start_year);
  const bool cash_flow = plan.spending.has_value();
  std::cout << "plan " << plan.start_year << "-" << plan.end_year << ' ' << retiretier::status_key(plan.filing.status)
            << (plan.state ? " + " + *plan.state : std::string()) << "  (" << units_label(dollars_year, inflation)
            << ")\n";
  const bool returns = !plan.returns_by_year.empty();
  std::cout << "  year filing ";
  if (returns) std::cout << "  return ";
  const bool has_payroll = r.total_payroll > retiretier::Money{};
  const bool has_early_penalty = r.total_early_withdrawal_penalty > retiretier::Money{};
  std::cout << "      RMDs       QCDs  withdrawn  converted    Soc.Sec        AGI    federal"
               "      state      IRMAA";
  if (has_payroll) std::cout << "    payroll";
  if (has_early_penalty) std::cout << "    penalty";
  std::cout << "  total tax";
  bool marketplace = false;
  for (const auto& p : plan.people) marketplace = marketplace || p.marketplace_benchmark_premium.has_value();
  if (marketplace) std::cout << "        PTC     health";
  if (cash_flow) std::cout << "   spending   cash end   unfunded";
  const bool brokerage = plan.has_brokerage();
  if (brokerage) std::cout << "  dividends       sold  gain/loss  brok. end  loss c/o";
  const bool has_events = !plan.life_events.empty() || !plan.mortgages.empty();
  if (has_events) std::cout << "  events net  mort. P&I  mort. end";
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
    if (returns) std::cout << std::setw(8) << percent(y.investment_return) << ' ';
    for (auto m : {rmd, qcd, withdrawn, converted, ss, y.federal.agi, y.federal.total_federal_tax(),
                   y.state ? y.state->tax : retiretier::Money{}}) {
      cell(m);
    }
    if (y.irmaa_unknown) {
      std::cout << std::setw(10) << "unknown" << ' ';
    } else {
      cell(y.irmaa_surcharge);
    }
    if (has_payroll) cell(y.payroll_tax);
    if (has_early_penalty) cell(y.early_withdrawal_penalty);
    cell(y.total_tax);
    if (marketplace) {
      cell(y.premium_tax_credit ? y.premium_tax_credit->credit : retiretier::Money{});
      cell(y.health_premiums);
    }
    if (cash_flow) {
      for (auto m : {y.spending, y.cash_end, y.unfunded}) cell(m);
    }
    if (brokerage) {
      for (auto m : {y.dividends, y.brokerage_sale, y.realized_gain, y.brokerage_end,
                     y.capital_loss_carryover_next.short_term + y.capital_loss_carryover_next.long_term}) {
        cell(m);
      }
    }
    if (has_events) {
      cell(y.event_cash_in - y.event_cash_out);
      cell(y.mortgage_payment);
      cell(y.mortgage_balance_end);
    }
    cell(trad);
    cell(roth);
    std::cout << ' ' << y.federal_rules;
    if (!y.ss_cola_published && y.year > plan.start_year) std::cout << ", assumed COLA";
    std::cout << '\n';
  }
  std::cout << "  totals: federal " << r.total_federal.to_string() << ", state " << r.total_state.to_string()
            << ", IRMAA " << r.total_irmaa.to_string();
  if (r.total_payroll > retiretier::Money{}) std::cout << ", payroll " << r.total_payroll.to_string();
  if (r.total_early_withdrawal_penalty > retiretier::Money{}) std::cout << ", early penalty " << r.total_early_withdrawal_penalty.to_string();
  std::cout << ", all " << r.total.to_string() << '\n';
  std::cout << "  peak IRMAA tier: " << peak_tier_text(r) << '\n';
  if (marketplace) {
    std::cout << "  Marketplace: premiums less the premium tax credit " << r.total_health_premiums.to_string()
              << " (credit " << r.total_premium_tax_credit.to_string() << "), paid like spending, not tax\n";
  }
  std::cout << "  ending balances: traditional " << r.ending_traditional.to_string() << ", Roth "
            << r.ending_roth.to_string();
  if (cash_flow) std::cout << ", cash " << r.ending_cash.to_string();
  if (brokerage) {
    std::cout << ", brokerage " << r.ending_brokerage.to_string() << " (basis " << r.ending_brokerage_basis.to_string()
              << ")";
  }
  if (r.ending_mortgage_balance > retiretier::Money{}) {
    std::cout << ", mortgage " << r.ending_mortgage_balance.to_string();
  }
  std::cout << '\n';
  if (!r.years.empty() && !r.years.back().cash_buckets.empty()) {
    std::cout << "  cash buckets (ending): ";
    const auto& cbs = r.years.back().cash_buckets;
    for (std::size_t i = 0; i < cbs.size(); ++i) {
      if (i > 0) std::cout << ", ";
      std::cout << cbs[i].name << ' ' << cbs[i].end.to_string();
    }
    std::cout << '\n';
  }
  if (!r.years.empty() && !r.years.back().brokerage_buckets.empty()) {
    std::cout << "  brokerage buckets (ending): ";
    const auto& bbs = r.years.back().brokerage_buckets;
    for (std::size_t i = 0; i < bbs.size(); ++i) {
      if (i > 0) std::cout << ", ";
      std::cout << bbs[i].name << ' ' << bbs[i].end.to_string() << " (basis " << bbs[i].basis_end.to_string() << ")";
    }
    std::cout << '\n';
  }
  if (!r.years.empty() && r.years.back().people.size() > 1) {
    std::cout << "  per person (ending): ";
    const auto& ps = r.years.back().people;
    for (std::size_t i = 0; i < ps.size(); ++i) {
      if (i > 0) std::cout << "; ";
      std::cout << ps[i].name << " traditional " << ps[i].traditional_end.to_string() << ", Roth "
                << ps[i].roth_end.to_string();
    }
    std::cout << '\n';
  }
  if (per_person) {
    std::cout << "  per person by year (" << units_label(dollars_year, inflation) << ")\n";
    std::cout << "  year person           age  trad. start        RMD  withdrawn  converted  Roth w/d    trad. end"
                 "   Roth end\n";
    for (const auto& y : r.years) {
      for (const auto& q : y.people) {
        std::cout << "  " << y.year << ' ' << std::left << std::setw(15) << q.name.substr(0, 15) << std::right
                  << std::setw(4) << q.age << ' ';
        for (auto m : {q.traditional_start, q.rmd, q.withdrawal, q.conversion, q.roth_withdrawal, q.traditional_end,
                       q.roth_end}) {
          std::cout << std::setw(10) << m.to_string() << ' ';
        }
        if (!q.alive) std::cout << " (deceased)";
        std::cout << '\n';
      }
    }
  }
  if (r.ending_after_tax) std::cout << "  ending value after tax: " << r.ending_after_tax->to_string() << '\n';
  print_heir_estate(plan, r);
  print_magi_irmaa(r, inflation.has_value());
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
  if (r.estate_over_exclusion_from) {
    std::cout << "  estate tax: from " << *r.estate_over_exclusion_from
              << " the estate would owe federal estate tax; " << r.ending_estate_tax.to_string()
              << " at the end\n"
                 "           (a planning estimate: see the year notes, and an estate attorney)\n";
  }
  for (const auto& y : r.years) {
    if (y.conversion_stopped_by == "irmaa") {
      std::cout << "  " << y.year << ": conversion stopped at the IRMAA tier " << *plan.conversions.max_irmaa_tier
                << " ceiling for " << y.irmaa_cap_premium_year.value_or(y.year + 2) << " (MAGI " << y.irmaa_magi_cap->to_string() << ")\n";
    } else if (y.conversion_stopped_by == "bracket") {
      std::cout << "  " << y.year << ": conversion stopped at the top of the "
                << y.conversion_limit_rate->to_string() << " federal bracket\n";
    } else if (y.conversion_stopped_by == "aca") {
      retiretier::Money converted;
      for (const auto& p : y.people) converted += p.conversion;
      if (converted == retiretier::Money{}) {
        std::cout << "  " << y.year << ": no conversion: household income is already over "
                  << *plan.conversions.max_aca_income_percent << "% of the poverty line ("
                  << y.aca_income_cap->to_string() << ")\n";
      } else {
        std::cout << "  " << y.year << ": conversion stopped at " << *plan.conversions.max_aca_income_percent
                  << "% of the poverty line (household income " << y.aca_income_cap->to_string()
                  << "), to keep the premium tax credit\n";
      }
    } else if (y.conversion_stopped_by == "balance") {
      std::cout << "  " << y.year << ": converted the whole remaining traditional balance\n";
    }
    for (const auto& note : y.notes) std::cout << "  " << y.year << ": " << note << '\n';
  }
  if (inflation) std::cout << "  note: the notes quote nominal amounts\n";
}
}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  if (args.empty()) return usage();
  try {
    if (args[0] == "--version") {
      std::cout << "retiretier " << retiretier::kVersion << '\n';
      return 0;
    }
    PassphraseSource pass_source;
    if (args[0] == "plan" || args[0] == "compare" || args[0] == "stress" || args[0] == "claiming" || args[0] == "best" ||
        args[0] == "search" || args[0] == "report" || args[0] == "encrypt" || args[0] == "decrypt" ||
        args[0] == "passwd" || args[0] == "change-passphrase" || args[0] == "backup" ||
        args[0] == "decrypt-export" || args[0] == "keychain") {
      extract_passphrase_flags(args, pass_source);
    }
    if (args[0] == "privacy-status") {
      bool as_json = false;
      for (std::size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--json") {
          as_json = true;
        } else {
          return usage();
        }
      }
      const retiretier::PrivacyPolicy policy{};
      const auto keychain = retiretier::create_os_keychain_store();
      if (as_json) {
        nlohmann::json j = {
            {"allow_update_checks", policy.network.allow_update_checks},
            {"allow_rules_update_checks", policy.network.allow_rules_update_checks},
            {"fully_offline", policy.network.is_fully_offline()},
            {"encrypted_only_exports", policy.encrypted_only_exports},
            {"keychain_available", keychain->is_available()},
            {"keychain_backend", keychain->backend_name()},
        };
        std::cout << j.dump(2) << '\n';
      } else {
        std::cout << "offline_by_default: " << (policy.network.is_fully_offline() ? "true" : "false") << '\n'
                  << "allow_update_checks: " << (policy.network.allow_update_checks ? "true" : "false") << '\n'
                  << "allow_rules_update_checks: " << (policy.network.allow_rules_update_checks ? "true" : "false") << '\n'
                  << "encrypted_only_exports: " << (policy.encrypted_only_exports ? "true" : "false") << '\n'
                  << "keychain_backend: " << keychain->backend_name() << '\n'
                  << "keychain_available: " << (keychain->is_available() ? "true" : "false") << '\n';
      }
      return 0;
    }
    if (args[0] == "keychain" && args.size() >= 2) {
      auto store = retiretier::create_os_keychain_store();
      if (args[1] == "status" && args.size() == 2) {
        std::cout << "backend: " << store->backend_name() << '\n'
                  << "available: " << (store->is_available() ? "true" : "false") << '\n';
        return 0;
      }
      if (args[1] == "store" && args.size() == 3) {
        if (!store->is_available()) {
          throw std::runtime_error("OS keychain is not available (" + store->backend_name() + ")");
        }
        retiretier::SecureBuffer pass = resolve_passphrase(pass_source, "Enter passphrase to store in OS keychain: ", false);
        const auto res = retiretier::store_plan_passphrase(*store, args[2], pass);
        pass.clear();
        if (!res.ok()) throw std::runtime_error("keychain store failed: " + res.message);
        std::cout << "stored passphrase in " << store->backend_name() << " for " << args[2] << '\n';
        return 0;
      }
      if (args[1] == "forget" && args.size() == 3) {
        if (!store->is_available()) {
          throw std::runtime_error("OS keychain is not available (" + store->backend_name() + ")");
        }
        const auto res = retiretier::remove_plan_passphrase(*store, args[2]);
        if (!res.ok() && res.status != retiretier::KeychainStatus::NotFound) {
          throw std::runtime_error("keychain forget failed: " + res.message);
        }
        std::cout << "removed saved passphrase for " << args[2] << '\n';
        return 0;
      }
      return usage();
    }
    if (args[0] == "backup" && args.size() >= 2) {
      const std::string in_path = args[1];
      std::optional<std::string> out_path;
      PassphraseSource backup_source;
      retiretier::KdfProfile profile = retiretier::KdfProfile::Moderate;
      for (std::size_t i = 2; i < args.size(); ++i) {
        if ((args[i] == "-o" || args[i] == "--out") && i + 1 < args.size()) {
          out_path = args[++i];
        } else if (args[i] == "--backup-passphrase-file" && i + 1 < args.size()) {
          backup_source.file = args[++i];
        } else if (args[i] == "--backup-passphrase-env" && i + 1 < args.size()) {
          backup_source.env = args[++i];
        } else if (args[i] == "--kdf" && i + 1 < args.size()) {
          profile = parse_kdf_profile(args[++i]);
        } else {
          return usage();
        }
      }
      if (!out_path) {
        throw std::invalid_argument("backup: specify -o <backup.rtplan>");
      }
      const bool src_encrypted = retiretier::is_encrypted_plan_file(in_path);
      std::optional<retiretier::SecureBuffer> src_pass;
      if (src_encrypted) {
        src_pass = resolve_plan_passphrase(pass_source, in_path, "Enter plan passphrase: ", false);
      }
      retiretier::SecureBuffer backup_pass;
      if (backup_source.file || backup_source.env) {
        backup_pass = resolve_passphrase(backup_source, "Enter backup passphrase: ", true);
      } else if (src_pass) {
        backup_pass = src_pass->clone();
      } else {
        backup_pass = resolve_passphrase(pass_source, "Enter backup passphrase: ", true);
      }
      retiretier::create_encrypted_plan_backup(in_path, *out_path, src_pass ? &*src_pass : nullptr, backup_pass, profile);
      if (src_pass) src_pass->clear();
      backup_pass.clear();
      std::cout << "wrote encrypted backup " << *out_path << '\n';
      return 0;
    }
    if (args[0] == "decrypt-export" && args.size() >= 2) {
      const std::string in_path = args[1];
      std::optional<std::string> out_path;
      for (std::size_t i = 2; i < args.size(); ++i) {
        if ((args[i] == "-o" || args[i] == "--out") && i + 1 < args.size()) {
          out_path = args[++i];
        } else {
          return usage();
        }
      }
      if (!out_path) {
        throw std::invalid_argument("decrypt-export: specify -o <out>");
      }
      retiretier::SecureBuffer pass = resolve_passphrase(pass_source, "Enter export passphrase: ", false);
      retiretier::DecryptedExport dec = retiretier::read_encrypted_export_file(in_path, pass);
      pass.clear();
      retiretier::write_file_atomic_private(*out_path, dec.plaintext.as_string_view());
      dec.plaintext.clear();
      std::cout << "decrypted export (" << dec.content_type << ") to " << *out_path << '\n';
      return 0;
    }
    if (args[0] == "encrypt" && args.size() >= 2) {
      const std::string in_path = args[1];
      std::optional<std::string> out_path;
      bool in_place = false;
      retiretier::KdfProfile profile = retiretier::KdfProfile::Moderate;
      for (std::size_t i = 2; i < args.size(); ++i) {
        if ((args[i] == "-o" || args[i] == "--out") && i + 1 < args.size()) {
          out_path = args[++i];
        } else if (args[i] == "--in-place") {
          in_place = true;
        } else if (args[i] == "--kdf" && i + 1 < args.size()) {
          profile = parse_kdf_profile(args[++i]);
        } else {
          return usage();
        }
      }
      if (in_place && out_path) {
        throw std::invalid_argument("encrypt: use either -o <path> or --in-place, not both");
      }
      if (!in_place && !out_path) {
        throw std::invalid_argument("encrypt: specify -o <out.rtplan> or --in-place");
      }
      const std::string target = in_place ? in_path : *out_path;
      retiretier::SecureBuffer pass = resolve_passphrase(pass_source, "Enter new passphrase: ", true);
      retiretier::encrypt_plan_file(in_path, target, pass, profile);
      pass.clear();
      std::cout << "encrypted " << target << '\n';
      return 0;
    }
    if (args[0] == "decrypt" && args.size() >= 2) {
      const std::string in_path = args[1];
      std::optional<std::string> out_path;
      bool in_place = false;
      bool encrypted_only = false;
      for (std::size_t i = 2; i < args.size(); ++i) {
        if ((args[i] == "-o" || args[i] == "--out") && i + 1 < args.size()) {
          out_path = args[++i];
        } else if (args[i] == "--in-place") {
          in_place = true;
        } else if (args[i] == "--encrypted-only") {
          encrypted_only = true;
        } else {
          return usage();
        }
      }
      if (encrypted_only) {
        retiretier::PrivacyPolicy policy;
        policy.encrypted_only_exports = true;
        retiretier::require_plaintext_export_allowed(policy, "plaintext plan decryption");
      }
      if (in_place && out_path) {
        throw std::invalid_argument("decrypt: use either -o <path> or --in-place, not both");
      }
      if (!in_place && !out_path) {
        throw std::invalid_argument("decrypt: specify -o <out.json> or --in-place");
      }
      const std::string target = in_place ? in_path : *out_path;
      retiretier::SecureBuffer pass = resolve_plan_passphrase(pass_source, in_path, "Enter plan passphrase: ", false);
      retiretier::decrypt_plan_file(in_path, target, pass);
      pass.clear();
      std::cout << "decrypted " << target << '\n';
      return 0;
    }
    if ((args[0] == "passwd" || args[0] == "change-passphrase") && args.size() >= 2) {
      const std::string path = args[1];
      PassphraseSource new_source;
      retiretier::KdfProfile profile = retiretier::KdfProfile::Moderate;
      for (std::size_t i = 2; i < args.size(); ++i) {
        if (args[i] == "--new-passphrase-file" && i + 1 < args.size()) {
          new_source.file = args[++i];
        } else if (args[i] == "--new-passphrase-env" && i + 1 < args.size()) {
          new_source.env = args[++i];
        } else if (args[i] == "--kdf" && i + 1 < args.size()) {
          profile = parse_kdf_profile(args[++i]);
        } else {
          return usage();
        }
      }
      retiretier::SecureBuffer old_pass = resolve_passphrase(pass_source, "Enter current passphrase: ", false);
      retiretier::SecureBuffer new_pass = resolve_passphrase(new_source, "Enter new passphrase: ", true);
      retiretier::change_plan_file_passphrase(path, old_pass, new_pass, profile);
      old_pass.clear();
      new_pass.clear();
      std::cout << "updated passphrase for " << path << '\n';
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
      std::string state_jur = "us-wi";
      const auto flag = std::find(rest.begin(), rest.end(), "--wi-exclude-conversions");
      if (flag != rest.end()) {
        wi_options.roth_conversions_qualify_for_retirement_subtraction = false;
        rest.erase(flag);
      }
      const auto state_flag = std::find(rest.begin(), rest.end(), "--state");
      if (state_flag != rest.end()) {
        if (state_flag + 1 == rest.end()) return usage();
        state_jur = *(state_flag + 1);
        if (!retiretier::is_supported_state(state_jur)) {
          throw std::invalid_argument("unsupported --state: " + state_jur +
                                      " (supported: us-wi, us-az, us-fl, us-tn, us-tx)");
        }
        rest.erase(state_flag, state_flag + 2);
      }
      retiretier::ProjectionAssumptions a;
      if (!parse_assumptions(rest, 3, a)) return usage();
      const auto household = read_household(args[2]);
      const auto rs = retiretier::resolve_rules(args[1], "us-federal", household.tax_year, a);
      const auto wi_rules = retiretier::resolve_rules(args[1], state_jur, household.tax_year, a);
      retiretier::Trace trace;
      const retiretier::Rules wi_view{wi_rules, trace};
      const auto taxes = retiretier::household_taxes(retiretier::Rules{rs, trace}, &wi_view, household, wi_options);
      const auto& h = taxes.household;
      const auto& t = taxes.federal;
      const auto& w = *taxes.state;
      const auto line = [](const char* label, retiretier::Money m) {
        const std::size_t n = std::string(label).size();
        std::cout << "  " << label << std::string(n < 34 ? 34 - n : 1, ' ') << m.to_string() << '\n';
      };
      std::cout << "federal " << h.tax_year << ' ' << retiretier::status_key(h.filing.status) << " (rules: "
                << rs.status();
      if (rs.projected_from()) std::cout << " from " << *rs.projected_from();
      std::cout << ")\n";
      const retiretier::Money zero;
      const bool capital = t.net_short_term != zero || t.net_long_term != zero;
      if (capital) {
        line("net short-term (Sch. D line 7)", t.net_short_term);
        line("net long-term (Sch. D line 15)", t.net_long_term);
        line("capital gain/loss (1040 line 7)", t.capital_gain_or_loss);
      }
      line("income before Social Security", t.income_before_social_security);
      line("provisional income", t.provisional_income);
      line("taxable Social Security", t.taxable_social_security);
      line("AGI", t.agi);
      if (const auto& sa = t.schedule_a) {
        std::cout << "  Schedule A"
                  << (t.itemized_for_amt ? " (smaller than the standard deduction, but itemizing lowers AMT more)"
                      : t.itemized   ? ""
                                     : " (not used: the standard deduction is larger)")
                  << '\n';
        line("  medical and dental (line 1)", sa->medical_expenses);
        line("  - 7.5% of AGI (line 3)", sa->medical_floor);
        line("  medical (line 4)", sa->medical);
        if (sa->taxes > zero) {
          line("  state income + real estate tax", sa->taxes);
          line("  SALT limit", sa->taxes_limit);
          line("  taxes (line 5e)", sa->taxes_deducted);
        }
        line("  mortgage interest (line 10)", sa->interest);
        if (sa->gifts > zero || sa->gifts_carryover_in > zero) {
          line("  gifts (line 11)", sa->gifts);
          if (sa->gifts_over_limit > zero) line("  - over 60% of AGI", sa->gifts_over_limit);
          if (sa->gifts_carryover_in > zero) {
            line("  carryover available", sa->gifts_carryover_in);
            line("  carryover used (line 14)", sa->gifts_carryover_used);
          }
          line("  - 0.5% of AGI floor", sa->gifts_floor);
          line("  gifts (line 15)", sa->gifts_deducted);
          if (sa->gifts_carryover_expired > zero) line("  carryover expired", sa->gifts_carryover_expired);
          for (const auto& c : sa->gifts_carryover_next) {
            line(("  carried to next year from " + std::to_string(c.year)).c_str(), c.amount);
          }
        }
        if (sa->overall_limitation > zero) line("  - overall limitation (IRC 68)", sa->overall_limitation);
        line("  total (line 18)", sa->total);
      }
      line(t.itemized ? "itemized deduction" : "standard deduction", t.deduction);
      if (t.charitable_deduction > zero) line("charitable, non-itemizer (12f)", t.charitable_deduction);
      line("senior deduction", t.senior_deduction);
      line("taxable income", t.taxable_income);
      if (t.preferential_income > retiretier::Money{}) {
        line("  ordinary taxable income", t.ordinary_taxable_income);
        line("  qual. dividends + LT gain at 0%", t.taxed_at_0);
        line("  at 15%", t.taxed_at_15);
        line("  at 20%", t.taxed_at_20);
      }
      line("federal income tax", t.federal_income_tax);
      // Form 6251, when AMT is owed or within $1,000 of it.
      if (const auto& m = t.amt;
          m.tentative_minimum_tax > zero && m.tentative_minimum_tax + retiretier::Money::dollars(1000) > m.regular_tax) {
        line("AMT: income before adjustments", m.income_before_adjustments);
        line(t.itemized ? "  + taxes deducted (line 2a)" : "  + standard deduction (line 2a)",
             m.taxes_or_standard_deduction);
        if (m.overall_limitation > zero) line("  - IRC 68 limitation", m.overall_limitation);
        if (m.separate_return_addition > zero) line("  + separate return addition", m.separate_return_addition);
        line("  AMT income (line 4)", m.amti);
        line("  - exemption (line 5)", m.exemption);
        line("  tentative minimum tax (line 9)", m.tentative_minimum_tax);
        line("  - regular tax (line 10)", m.regular_tax);
        line("AMT (line 11)", m.amt);
      }
      if (t.net_investment_income > retiretier::Money{}) {
        line("net investment income", t.net_investment_income);
        line("net investment income tax", t.niit);
      }
      line("IRMAA MAGI (sets tier 2 years on)", t.irmaa_magi);
      if (t.capital_loss_carryover_short_next != zero || t.capital_loss_carryover_long_next != zero) {
        line("loss carryover to next, short", t.capital_loss_carryover_short_next);
        line("loss carryover to next, long", t.capital_loss_carryover_long_next);
      }

      if (state_jur != "us-wi") {
        const std::string sname(retiretier::state_display_name(state_jur));
        std::cout << state_jur << " (" << sname << ") " << h.tax_year << " (rules: " << wi_rules.status();
        if (wi_rules.projected_from()) std::cout << " from " << *wi_rules.projected_from();
        std::cout << ")\n";
        line("federal AGI", w.federal_agi);
        if (state_jur == "us-az") {
          if (w.addition_state_municipal_interest > zero) {
            line("+ non-AZ municipal interest", w.addition_state_municipal_interest);
          }
          line("- taxable Social Security", w.subtraction_social_security);
          if (w.subtraction_us_government_interest > zero) {
            line("- U.S. government interest", w.subtraction_us_government_interest);
          }
          line("Arizona income", w.wisconsin_income);
          line("standard deduction", w.standard_deduction);
          if (w.exemptions > zero) line("age 65+ exemption", w.exemptions);
          line("taxable income", w.taxable_income);
          line("Arizona tax (2.5% flat)", w.tax);
        } else {
          line((sname + " tax (0% rate)").c_str(), w.tax);
        }
        line(("total federal + " + sname).c_str(), t.total_federal_tax() + w.tax);
        for (const auto& use : trace.uses()) {
          std::cout << "  used " << use.rule_id << " (" << use.kind << ", " << use.jurisdiction << ' '
                    << use.rules_tax_year << (use.stale ? ", STALE" : "") << ")\n";
          if (!use.method.empty()) std::cout << "      " << use.method << '\n';
        }
        return 0;
      }
      std::cout << "wisconsin " << h.tax_year << " (rules: " << wi_rules.status();
      if (wi_rules.projected_from()) std::cout << " from " << *wi_rules.projected_from();
      std::cout << ")\n";
      line("federal AGI", w.federal_agi);
      line("+ state/municipal interest", w.addition_state_municipal_interest);
      line("- taxable Social Security", w.subtraction_social_security);
      line("- U.S. government interest", w.subtraction_us_government_interest);
      if (capital || w.wd_net_gain_or_loss != zero) {
        line("capital gain adjustment (Sch. WD)", w.capital_gain_adjustment);
        if (w.subtraction_capital_gain > zero) line("  (30% of LT gain excluded)", w.subtraction_capital_gain);
      }
      line("- retirement subtraction (67+)", w.subtraction_retirement);
      if (w.subtraction_medical_care_insurance > zero) {
        line("- medical care insurance", w.subtraction_medical_care_insurance);
      }
      line("Wisconsin income", w.wisconsin_income);
      line("standard deduction", w.standard_deduction);
      line("exemptions", w.exemptions);
      line("taxable income", w.taxable_income);
      line("Wisconsin tax (before credits)", w.tax_before_credits);
      // Gifts under the IRC Wisconsin adopts, when they differ from the
      // year's gifts (Schedule I line 1c).
      if (w.gifts_over_limit > zero || w.gifts_carryover_in > zero) {
        line("  WI gifts (Sch. I line 1c)", w.gifts);
        if (w.gifts_over_limit > zero) line("  - over 50% of AGI", w.gifts_over_limit);
        if (w.gifts_carryover_in > zero) {
          line("  WI carryover available", w.gifts_carryover_in);
          line("  WI carryover used", w.gifts_carryover_used);
        }
        line("  WI gifts allowed", w.gifts_allowed);
        if (w.gifts_carryover_expired > zero) line("  WI carryover expired", w.gifts_carryover_expired);
        for (const auto& c : w.gifts_carryover_next) {
          line(("  WI carried to next year from " + std::to_string(c.year)).c_str(), c.amount);
        }
      }
      if (h.expenses.wi_mortgage_interest) line("  WI mortgage interest", w.itemized_interest);
      // IRC 68 as Wisconsin adopts it, over the applicable amount.
      if (w.itemized_limitation_waived) std::cout << "  WI IRC 68 limitation waived: federal AMT is owed\n";
      if (w.itemized_limitation_waiver_undone) {
        std::cout << "  WI IRC 68 limitation kept: waiving it would leave no federal AMT\n";
      }
      if (w.itemized_limitation > zero) {
        line("  WI IRC 68 applicable amount", w.itemized_limitation_threshold);
        line("  WI limited deductions", w.itemized_limited_deductions);
        line("  WI IRC 68 reduction", w.itemized_limitation);
        const std::string share_label = "  WI share left";
        std::cout << "  " << share_label << std::string(34 - share_label.size(), ' ')
                  << w.itemized_limitation_share->to_string() << '\n';
        line("  - interest and gifts limited", w.itemized_limited_away);
      }
      if (w.itemized_total > zero || w.itemized_deduction_credit > zero) {
        line("  itemized total (Sch. 1 line 5)", w.itemized_total);
        line("- itemized deduction credit", w.itemized_deduction_credit);
      }
      if (w.school_property_tax_credit > zero) line("- school property tax credit", w.school_property_tax_credit);
      if (w.credits > zero) {
        line("credits allowed (up to the tax)", w.credits);
        line("Wisconsin net tax", w.net_tax);
      }
      if (w.homestead_property_taxes > zero) {
        std::cout << "  homestead credit (Schedule H)\n";
        line("  household income (line 12c)", w.homestead_household_income);
        line("  property tax + rent (line 15)", w.homestead_property_taxes);
        line("- homestead credit (refundable)", w.homestead_credit);
        if (w.homestead_credit > zero) line("Wisconsin tax less refund", w.tax);
      }
      if (w.capital_loss_carryover_short_next != zero || w.capital_loss_carryover_long_next != zero) {
        line("WI loss carryover, short", w.capital_loss_carryover_short_next);
        line("WI loss carryover, long", w.capital_loss_carryover_long_next);
      }
      if (w.retirement_subtraction_declined > zero) {
        std::cout << "  note: the 67+ subtraction (" << w.retirement_subtraction_declined.to_string()
                  << ") is not claimed: the credits it would bar save more (net tax " << w.tax.to_string()
                  << " instead of " << w.other_choice_tax->to_string() << ")\n";
      } else if (w.credits_barred) {
        std::cout << "  note: the 67+ subtraction bars all Wisconsin credits this year";
        if (w.credits_given_up > zero) {
          std::cout << " (" << w.credits_given_up.to_string() << " given up; net tax without it would be "
                    << w.other_choice_tax->to_string() << ")";
        }
        std::cout << "\n";
      }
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
    if (args[0] == "claiming" && args.size() >= 3) {
      const auto plans = retiretier::plans_from_json(load_plan_doc(args[2], pass_source));
      if (plans.size() != 1) throw std::invalid_argument("claiming: a plan file without variants");
      const retiretier::Plan& plan = plans[0].plan;
      retiretier::ClaimingSpec spec;
      std::vector<retiretier::AgeYM> ages = retiretier::whole_claiming_ages();
      for (std::size_t i = 3; i < args.size(); i += 2) {
        if (args[i] == "--real") {
          spec.inflation = real_inflation(plan);
          --i;  // takes no value
          continue;
        }
        if (i + 1 >= args.size()) return usage();
        if (args[i] == "--ages") {
          ages.clear();
          for (const auto& a : split_list(args[i + 1])) ages.push_back(retiretier::parse_age_ym(a));
        } else if (args[i] == "--survivor-ages") {
          for (const auto& a : split_list(args[i + 1])) spec.survivor_ages.push_back(retiretier::parse_age_ym(a));
        } else if (args[i] == "--horizons") {
          for (const auto& y : split_list(args[i + 1])) {
            std::size_t used = 0;
            spec.horizons.push_back(std::stoi(y, &used));
            if (used != y.size()) throw std::invalid_argument("--horizons: years, e.g. 2040,2050");
          }
        } else if (args[i] == "--threads") {
          spec.threads = static_cast<unsigned>(std::stoul(args[i + 1]));
        } else {
          return usage();
        }
      }
      spec.ages.assign(plan.people.size(), ages);
      retiretier::RulesCache cache(args[1]);
      const auto result = retiretier::compare_claiming(plan, spec, cache);
      const auto survivor = retiretier::compare_survivor_ages(plan, spec, cache);
      if (!spec.survivor_ages.empty() && !survivor) {
        throw std::invalid_argument("--survivor-ages: the plan has no survivor (a death_date, or late_spouse)");
      }
      const auto& rules_set = cache.get("us-federal", plan.start_year, plan.rules_growth);
      print_claiming(plan, spec, result, survivor, retiretier::Rules::untraced(rules_set));
      return 0;
    }
    if (args[0] == "best" && args.size() >= 3) {
      const auto plans = retiretier::plans_from_json(load_plan_doc(args[2], pass_source));
      const retiretier::Plan& plan = plans[0].plan;
      retiretier::BestPlanSpec spec;
      std::optional<std::string> out_path, returns_path;
      retiretier::StressSpec market;
      bool have_stocks = false, have_fees = false;
      bool nominal = false;
      for (std::size_t i = 3; i < args.size(); i += 2) {
        if (args[i] == "--nominal") {
          nominal = true;
          --i;  // takes no value
          continue;
        }
        if (i + 1 >= args.size()) return usage();
        if (args[i] == "-o") {
          out_path = args[i + 1];
        } else if (args[i] == "--returns") {
          returns_path = args[i + 1];
        } else if (args[i] == "--stocks") {
          market.stock_share = retiretier::Decimal::parse(args[i + 1]);
          have_stocks = true;
        } else if (args[i] == "--fees") {
          market.fee = retiretier::Decimal::parse(args[i + 1]);
          have_fees = true;
        } else if (args[i] == "--try-all") {
          spec.try_all = std::stoul(args[i + 1]);
        } else if (args[i] == "--threads") {
          spec.threads = static_cast<unsigned>(std::stoul(args[i + 1]));
        } else {
          return usage();
        }
      }
      const retiretier::Decimal inflation = retiretier::plan_inflation(plan);
      if (!nominal && !inflation.is_zero()) spec.inflation = inflation;
      retiretier::RulesCache cache(args[1]);
      if (returns_path.has_value() != have_stocks) {
        throw std::invalid_argument("--returns and --stocks go together: the market history and the share in stocks");
      }
      if (have_fees && !returns_path) throw std::invalid_argument("--fees needs --returns: fees apply to the market check");
      const auto result = retiretier::find_best_plan(plan, spec, cache);
      print_best(plan, spec, result, cache);
      std::vector<std::string> markets;
      if (returns_path && result.improves) {
        market.inflation = inflation.is_zero() ? retiretier::Decimal::parse("0.025") : inflation;
        market.threads = spec.threads;
        markets = retiretier::market_check(plan, result, retiretier::load_return_history(*returns_path), market, args[1]);
        std::cout << "\nin bad markets\n";
        for (const auto& m : markets) std::cout << "  - " << m << '\n';
      }
      if (plans.size() > 1) std::cout << "\nnote: searched the base plan; its variants were not used\n";
      if (out_path) {
        const std::time_t now = std::time(nullptr);
        char date[32] = "";
        std::strftime(date, sizeof date, "%Y-%m-%d", std::localtime(&now));
        std::ofstream file(*out_path, std::ios::binary);
        file << retiretier::accountant_summary_html(plan, result, {plans[0].name, date, spec.inflation, markets}, cache);
        file.close();
        if (!file) throw std::runtime_error("cannot write " + *out_path);
        std::cout << "\nwrote " << *out_path << "; it holds names and amounts from the plan\n";
      }
      return 0;
    }
    if (args[0] == "search" && args.size() >= 3) {
      const auto plans = retiretier::plans_from_json(load_plan_doc(args[2], pass_source));
      const retiretier::Plan& plan = plans[0].plan;  // variants are set by hand; the search replaces them
      retiretier::SearchSpec spec;
      std::size_t top = 10;
      bool nominal = false;
      for (std::size_t i = 3; i < args.size(); i += 2) {
        if (args[i] == "--nominal") {
          nominal = true;
          --i;  // takes no value
          continue;
        }
        if (i + 1 >= args.size()) return usage();
        if (search_flag(args[i], args[i + 1], spec)) continue;
        if (args[i] == "--top") {
          top = std::stoul(args[i + 1]);
        } else if (args[i] == "--threads") {
          spec.threads = static_cast<unsigned>(std::stoul(args[i + 1]));
        } else {
          return usage();
        }
      }
      const retiretier::Decimal inflation = retiretier::plan_inflation(plan);
      if (!nominal && !inflation.is_zero()) spec.inflation = inflation;
      retiretier::RulesCache cache(args[1]);
      print_search(plan, spec, retiretier::search_strategies(plan, spec, cache), top);
      if (plans.size() > 1) std::cout << "  note: searched the base plan; its variants were not used\n";
      return 0;
    }
    if (args[0] == "report" && args.size() >= 3) {
      std::optional<std::string> out_path, returns_path;
      std::optional<std::vector<retiretier::AgeYM>> claiming_ages;
      std::vector<int> claiming_horizons;
      retiretier::StressSpec spec;
      bool have_stocks = false, have_inflation = false, stress_flags = false;
      bool search = false, search_flags = false;
      bool encrypt_output = false, encrypted_only = false;
      PassphraseSource export_pass_source;
      retiretier::KdfProfile export_kdf = retiretier::KdfProfile::Moderate;
      retiretier::SearchSpec search_spec;
      for (std::size_t i = 3; i < args.size(); i += 2) {
        if (args[i] == "--search") {
          search = true;
          --i;  // takes no value
          continue;
        }
        if (args[i] == "--encrypt-output") {
          encrypt_output = true;
          --i;
          continue;
        }
        if (args[i] == "--encrypted-only") {
          encrypted_only = true;
          --i;
          continue;
        }
        if (i + 1 >= args.size()) return usage();
        if (search_flag(args[i], args[i + 1], search_spec)) {
          search_flags = true;
          continue;
        }
        if (args[i] == "-o" || args[i] == "--out") {
          out_path = args[i + 1];
        } else if (args[i] == "--export-passphrase-file") {
          export_pass_source.file = args[i + 1];
        } else if (args[i] == "--export-passphrase-env") {
          export_pass_source.env = args[i + 1];
        } else if (args[i] == "--kdf") {
          export_kdf = parse_kdf_profile(args[i + 1]);
        } else if (args[i] == "--returns") {
          returns_path = args[i + 1];
        } else if (args[i] == "--claiming") {
          claiming_ages = std::vector<retiretier::AgeYM>{};
          if (args[i + 1] == "all") {
            claiming_ages = retiretier::whole_claiming_ages();
          } else {
            for (const auto& a : split_list(args[i + 1])) claiming_ages->push_back(retiretier::parse_age_ym(a));
          }
        } else if (args[i] == "--claiming-horizons") {
          for (const auto& y : split_list(args[i + 1])) {
            std::size_t used = 0;
            claiming_horizons.push_back(std::stoi(y, &used));
            if (used != y.size()) throw std::invalid_argument("--claiming-horizons: years, e.g. 2040,2050");
          }
        } else if (stress_flag(args[i], args[i + 1], spec, have_stocks, have_inflation)) {
          stress_flags = true;
        } else {
          return usage();
        }
      }
      if (!out_path) {
        std::cerr << "error: report needs -o <report.html>\n";
        return 2;
      }
      if (encrypted_only && !encrypt_output) {
        retiretier::PrivacyPolicy policy;
        policy.encrypted_only_exports = true;
        retiretier::require_plaintext_export_allowed(policy, "unencrypted HTML report export");
      }
      if (search_flags && !search) {
        std::cerr << "error: search flags need --search\n";
        return 2;
      }
      const bool parametric = spec.method == retiretier::StressSpec::Method::Parametric;
      if (returns_path && !parametric && (!have_stocks || !have_inflation)) {
        std::cerr << "error: a stress test (--returns) needs --stocks and --inflation\n";
        return 2;
      }
      if (!returns_path && !parametric && stress_flags) {
        std::cerr << "error: stress-test flags need --returns <returns.json> or --parametric <N>\n";
        return 2;
      }
      if (!claiming_ages && !claiming_horizons.empty()) {
        std::cerr << "error: --claiming-horizons needs --claiming\n";
        return 2;
      }
      const auto plans = retiretier::plans_from_json(load_plan_doc(args[2], pass_source));
      retiretier::RulesCache cache(args[1]);
      std::vector<retiretier::PlanResult> results;
      for (const auto& np : plans) results.push_back(retiretier::run_plan(np.plan, cache));
      std::optional<retiretier::ReportStress> stress;
      if (parametric) {
        if (!have_inflation) {
          const retiretier::Decimal pi = retiretier::plan_inflation(plans[0].plan);
          spec.inflation = pi.is_zero() ? retiretier::Decimal::parse("0.025") : pi;
        }
        stress = retiretier::ReportStress{spec, 0, 0, retiretier::run_parametric_monte_carlo(plans, spec, args[1])};
      } else if (returns_path) {
        const auto history = retiretier::load_return_history(*returns_path);
        stress = retiretier::ReportStress{spec, history.years.front().year, history.years.back().year,
                                          retiretier::run_stress(plans, history, spec, args[1])};
      }
      std::optional<retiretier::ReportClaiming> claiming;
      if (claiming_ages) {
        retiretier::ClaimingSpec cs;
        cs.ages.assign(plans[0].plan.people.size(), *claiming_ages);
        cs.horizons = claiming_horizons;
        claiming = retiretier::ReportClaiming{cs, retiretier::compare_claiming(plans[0].plan, cs, cache), std::nullopt,
                                              retiretier::compare_survivor_ages(plans[0].plan, cs, cache), std::nullopt};
      }
      // Start-year dollars for the page's toggle, at the base plan's inflation.
      const retiretier::Decimal inflation = retiretier::plan_inflation(plans[0].plan);
      const std::size_t claiming_runs =
          claiming ? claiming->result.runs.size() + (claiming->survivor ? claiming->survivor->result.runs.size() : 0) : 0;
      if (claiming && !inflation.is_zero()) {
        retiretier::ClaimingSpec cs = claiming->spec;
        cs.inflation = inflation;
        claiming->real_result = retiretier::compare_claiming(plans[0].plan, cs, cache);
        claiming->real_survivor = retiretier::compare_survivor_ages(plans[0].plan, cs, cache);
      }
      std::optional<retiretier::ReportSearch> searched;
      if (search) {
        searched = retiretier::ReportSearch{retiretier::search_strategies(plans[0].plan, search_spec, cache), std::nullopt};
        if (!inflation.is_zero()) {
          search_spec.inflation = inflation;
          searched->real_result = retiretier::search_strategies(plans[0].plan, search_spec, cache);
        }
      }
      const auto html = retiretier::report_html(
          retiretier::report_data(plans, results, stress ? &*stress : nullptr, claiming ? &*claiming : nullptr,
                                  inflation, searched ? &*searched : nullptr));
      if (encrypt_output) {
        const PassphraseSource& eff_src =
            (export_pass_source.file || export_pass_source.env) ? export_pass_source : pass_source;
        retiretier::SecureBuffer export_pass =
            resolve_plan_passphrase(eff_src, args[2], "Enter passphrase for encrypted report: ", true);
        retiretier::write_encrypted_export_file(*out_path, html, "text/html", export_pass, export_kdf);
        export_pass.clear();
        std::cout << "wrote encrypted report " << *out_path << " (" << plans.size()
                  << (plans.size() == 1 ? " plan" : " plans");
        if (stress) std::cout << ", " << stress->result.sequences.size() << " stress runs";
        if (claiming) std::cout << ", " << claiming_runs << " claiming combinations";
        if (searched) std::cout << ", " << searched->result.combinations << " strategies searched";
        std::cout << ")\n";
      } else {
        std::ofstream out(*out_path, std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write " + *out_path);
        out << html;
        out.close();
        if (!out) throw std::runtime_error("cannot write " + *out_path);
        std::cout << "wrote " << *out_path << " (" << plans.size() << (plans.size() == 1 ? " plan" : " plans");
        if (stress) std::cout << ", " << stress->result.sequences.size() << " stress runs";
        if (claiming) std::cout << ", " << claiming_runs << " claiming combinations";
        if (searched) std::cout << ", " << searched->result.combinations << " strategies searched";
        std::cout << "); open it in a browser\n";
      }
      return 0;
    }
    if (args[0] == "compare" && args.size() >= 4) {
      // Files come first and flags after, in any order.
      std::vector<std::string> files, flags;
      for (std::size_t i = 2; i < args.size(); ++i) {
        if (args[i].starts_with("--")) {
          flags.push_back(args[i]);
        } else if (flags.empty() || (flags.back() != "--heir-rate" && flags.back() != "--real-base-year")) {
          files.push_back(args[i]);
        } else {
          flags.back() += " " + args[i];
        }
      }
      if (files.size() >= 2) return compare_files(args[1], files, flags, pass_source);
      if (std::find(flags.begin(), flags.end(), "--variants") != flags.end()) {
        throw std::invalid_argument("--variants is for comparing two files or more; one file's variants are always compared");
      }
    }
    bool per_person = false;
    bool real_flag = false;
    std::optional<int> base_year_flag;
    bool json_flag = false;
    bool csv_flag = false;
    std::optional<retiretier::Decimal> heir_rate_flag;
    bool plan_args_ok = args.size() >= 3;
    std::string flag_error;
    for (std::size_t i = 3; i < args.size(); ++i) {
      if (args[i] == "--real") {
        real_flag = true;
      } else if (args[i] == "--per-person" && args[0] == "plan") {
        per_person = true;
      } else if (args[i] == "--json" && (args[0] == "plan" || args[0] == "compare")) {
        json_flag = true;
      } else if (args[i] == "--csv" && (args[0] == "plan" || args[0] == "compare")) {
        csv_flag = true;
      } else if (args[i] == "--heir-rate" && (args[0] == "plan" || args[0] == "compare")) {
        if (i + 1 >= args.size()) {
          flag_error = "--heir-rate needs a rate, e.g. --heir-rate 0.32";
          break;
        }
        const std::string& v = args[++i];
        try {
          const auto rate = retiretier::Decimal::parse(v);
          if (rate < retiretier::Decimal{} || retiretier::Decimal::parse("1") < rate) {
            throw std::invalid_argument("between 0 and 1");
          }
          heir_rate_flag = rate;
        } catch (const std::exception& e) {
          flag_error = "--heir-rate: a rate from 0 to 1, e.g. 0.32 (got '" + v + "': " + e.what() + ")";
          break;
        }
      } else if (args[i] == "--real-base-year" && (args[0] == "plan" || args[0] == "compare")) {
        if (i + 1 >= args.size()) {
          flag_error = "--real-base-year needs a year, e.g. --real-base-year 2026";
          break;
        }
        const std::string& v = args[++i];
        const bool digits = v.size() == 4 && std::all_of(v.begin(), v.end(), [](unsigned char c) { return c >= '0' && c <= '9'; });
        const int y = digits ? std::stoi(v) : 0;
        if (!digits || y < 1900 || y > 2200) {
          flag_error = "--real-base-year: a four-digit year from 1900 to 2200 (got '" + v + "')";
          break;
        }
        base_year_flag = y;
      } else {
        plan_args_ok = false;
      }
    }
    if ((args[0] == "plan" || args[0] == "compare") && plan_args_ok) {
      if (!flag_error.empty()) throw std::invalid_argument(flag_error);
      if (json_flag && csv_flag) throw std::invalid_argument("--json and --csv cannot be used together");
      const bool real = real_flag || base_year_flag.has_value();  // --real-base-year implies --real
      const OutputFormat format = json_flag ? OutputFormat::Json : csv_flag ? OutputFormat::Csv : OutputFormat::Table;
      const auto doc = load_plan_doc(args[2], pass_source);
      if (args[0] == "compare") {
        auto plans = retiretier::plans_from_json(doc);
        if (heir_rate_flag) {
          for (auto& np : plans) np.plan.heir_marginal_rate = heir_rate_flag;
        }
        retiretier::RuleFreshnessOptions fresh_opts;
        int min_start = plans[0].plan.start_year;
        int max_end = plans[0].plan.end_year;
        for (const auto& np : plans) {
          min_start = std::min(min_start, np.plan.start_year);
          max_end = std::max(max_end, np.plan.end_year);
          if (fresh_opts.plan_state.empty() && np.plan.state && !np.plan.state->empty()) {
            fresh_opts.plan_state = *np.plan.state;
          }
        }
        fresh_opts.plan_start_year = min_start;
        fresh_opts.plan_end_year = max_end;
        const auto freshness = retiretier::assess_rule_freshness(args[1], fresh_opts);
        for (const auto& w : freshness.warnings) {
          std::cerr << "warning: " << w.message << '\n';
        }
        std::size_t width = 8;
        for (const auto& np : plans) width = std::max(width, np.name.size());
        std::optional<retiretier::Decimal> inflation;
        if (real) inflation = real_inflation(plans[0].plan);
        // One base year for every plan: the earliest start year, unless
        // --real-base-year names one, so plans that start in different years
        // compare in the same dollars.
        int base_year = plans[0].plan.start_year;
        for (const auto& np : plans) base_year = std::min(base_year, np.plan.start_year);
        if (base_year_flag) base_year = *base_year_flag;
        std::vector<std::pair<std::string, retiretier::PlanResult>> runs;
        for (const auto& np : plans) {
          auto r = retiretier::run_plan(np.plan, args[1]);
          if (inflation) r = retiretier::to_base_year_dollars(np.plan, r, *inflation, base_year);
          runs.emplace_back(np.name, std::move(r));
        }
        if (format == OutputFormat::Csv) {
          csv_compare(runs);
          return 0;
        }
        if (format == OutputFormat::Json) {
          nlohmann::json out{{"format", 1},
                             {"generator", std::string("RetireTier ") + retiretier::kVersion},
                             {"command", "compare"}};
          out.update(dollars_json(inflation, base_year));
          out["money_unit"] = "cents";
          out["rule_freshness"] = freshness.to_json();
          out["plans"] = nlohmann::json::array();
          for (std::size_t k = 0; k < plans.size(); ++k) {
            auto pj = retiretier::plan_result_json(plans[k], runs[k].second);
            add_peak_tier(pj, runs[k].second);
            out["plans"].push_back(std::move(pj));
          }
          std::cout << out.dump(2) << '\n';
          return 0;
        }
        int first = plans[0].plan.start_year, last = plans[0].plan.end_year;
        for (const auto& np : plans) {
          first = std::min(first, np.plan.start_year);
          last = std::max(last, np.plan.end_year);
        }
        bool has_payroll = false;
        bool has_early_penalty = false;
        for (const auto& [name, r] : runs) {
          if (r.total_payroll > retiretier::Money{}) has_payroll = true;
          if (r.total_early_withdrawal_penalty > retiretier::Money{}) has_early_penalty = true;
        }
        std::cout << "compare " << first << "-" << last << "  ("
                  << units_label(real ? base_year : plans[0].plan.start_year, inflation) << ")\n";
        std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << "plan" << std::right
                  << "    federal      state      IRMAA";
        if (has_payroll) std::cout << "    payroll";
        if (has_early_penalty) std::cout << "    penalty";
        std::cout << "  total tax   unfunded  trad. end   Roth end   cash end  brokerage  after tax\n";
        bool unknown = false;
        bool no_rate = false;
        for (const auto& [name, r] : runs) {
          std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << name << std::right << ' ';
          for (auto m : {r.total_federal, r.total_state, r.total_irmaa}) cell(m);
          if (has_payroll) cell(r.total_payroll);
          if (has_early_penalty) cell(r.total_early_withdrawal_penalty);
          for (auto m : {r.total, r.total_unfunded, r.ending_traditional, r.ending_roth, r.ending_cash,
                         r.ending_brokerage}) {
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
        std::cout << "  peak IRMAA tier: ";
        for (std::size_t k = 0; k < runs.size(); ++k) {
          std::cout << (k ? "; " : "") << runs[k].first << ' ' << peak_tier_text(runs[k].second);
        }
        std::cout << '\n';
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
        print_heir_compare(plans, runs, width);
        return 0;
      }
      auto plan = retiretier::plan_from_json(doc);
      if (heir_rate_flag) plan.heir_marginal_rate = heir_rate_flag;
      retiretier::RuleFreshnessOptions fresh_opts;
      fresh_opts.plan_start_year = plan.start_year;
      fresh_opts.plan_end_year = plan.end_year;
      if (plan.state && !plan.state->empty()) fresh_opts.plan_state = *plan.state;
      const auto freshness = retiretier::assess_rule_freshness(args[1], fresh_opts);
      for (const auto& w : freshness.warnings) {
        std::cerr << "warning: " << w.message << '\n';
      }
      auto r = retiretier::run_plan(plan, args[1]);
      std::optional<retiretier::Decimal> inflation;
      const int base_year = base_year_flag.value_or(plan.start_year);
      if (real) {
        inflation = real_inflation(plan);
        r = retiretier::to_base_year_dollars(plan, r, *inflation, base_year);
      }
      if (format == OutputFormat::Csv) {
        csv_plan(r, per_person);
        return 0;
      }
      if (format == OutputFormat::Json) {
        nlohmann::json out{{"format", 1},
                           {"generator", std::string("RetireTier ") + retiretier::kVersion},
                           {"command", "plan"}};
        out.update(dollars_json(inflation, base_year));
        out["money_unit"] = "cents";
        out["rule_freshness"] = freshness.to_json();
        auto pj = retiretier::plan_result_json(retiretier::NamedPlan{"plan", plan}, r);
        if (doc.contains("name") && doc["name"].is_string()) pj["name"] = doc["name"];
        add_peak_tier(pj, r);
        out["plan"] = std::move(pj);
        std::cout << out.dump(2) << '\n';
        return 0;
      }
      print_plan(plan, r, inflation, per_person, base_year);
      return 0;
    }
    if (args[0] == "monte-carlo" && args.size() >= 3) {
      retiretier::StressSpec spec;
      spec.method = retiretier::StressSpec::Method::Parametric;
      bool have_stocks = false, have_inflation = false, json_out = false;
      for (std::size_t i = 3; i < args.size(); i += 2) {
        if (args[i] == "--json") {
          json_out = true;
          --i;
          continue;
        }
        if (i + 1 >= args.size()) return usage();
        if (!stress_flag(args[i], args[i + 1], spec, have_stocks, have_inflation)) {
          return usage();
        }
      }
      spec.method = retiretier::StressSpec::Method::Parametric;
      const auto plans = retiretier::plans_from_json(load_plan_doc(args[2], pass_source));
      const auto& base = plans[0].plan;
      if (!have_inflation) {
        const retiretier::Decimal pi = retiretier::plan_inflation(base);
        spec.inflation = pi.is_zero() ? retiretier::Decimal::parse("0.025") : pi;
      }
      const auto result = retiretier::run_parametric_monte_carlo(plans, spec, args[1]);
      const auto summary = retiretier::summarize_stress(result);
      const std::size_t runs = result.sequences.size();
      if (json_out) {
        nlohmann::json jplans = nlohmann::json::array();
        for (std::size_t k = 0; k < summary.size(); ++k) {
          const auto& s = summary[k];
          nlohmann::json short_runs = nlohmann::json::array();
          for (std::size_t idx : s.short_runs) {
            short_runs.push_back({{"run", result.sequences[idx].label},
                                  {"first_unfunded_year", *result.plans[k].runs[idx].first_unfunded_year}});
          }
          nlohmann::json bands = nlohmann::json::array();
          for (const auto& b : result.plans[k].bands) {
            bands.push_back({{"year", b.year},
                             {"p10", b.p10.cents()},
                             {"p25", b.p25.cents()},
                             {"p50", b.p50.cents()},
                             {"p75", b.p75.cents()},
                             {"p90", b.p90.cents()},
                             {"p10_real", b.p10_real.cents()},
                             {"p25_real", b.p25_real.cents()},
                             {"p50_real", b.p50_real.cents()},
                             {"p75_real", b.p75_real.cents()},
                             {"p90_real", b.p90_real.cents()}});
          }
          const double rate = runs > 0 ? static_cast<double>(s.funded) / static_cast<double>(runs) : 0.0;
          jplans.push_back({{"name", s.name},
                            {"funded", s.funded},
                            {"runs", runs},
                            {"funding_success_rate", rate},
                            {"beats_base", s.beats_base ? nlohmann::json(*s.beats_base) : nlohmann::json(nullptr)},
                            {"p10", s.p10.cents()},
                            {"p25", s.p25.cents()},
                            {"p50", s.p50.cents()},
                            {"p75", s.p75.cents()},
                            {"p90", s.p90.cents()},
                            {"median_tax", s.median_tax.cents()},
                            {"worst_run", result.sequences[s.worst].label},
                            {"worst_ending", result.plans[k].runs[s.worst].ending_after_tax_real.cents()},
                            {"short_runs", short_runs},
                            {"bands", bands}});
        }
        nlohmann::json out{{"method", "parametric"},
                           {"trials", runs},
                           {"seed", spec.seed},
                           {"mean_return", spec.mean_return.to_string()},
                           {"stddev_return", spec.stddev_return.to_string()},
                           {"fee", spec.fee.to_string()},
                           {"inflation", spec.inflation.to_string()},
                           {"start_year", base.start_year},
                           {"end_year", base.end_year},
                           {"plans", jplans}};
        std::cout << out.dump(2) << '\n';
        return 0;
      }
      const int length = base.end_year - base.start_year + 1;
      std::cout << "monte-carlo " << base.start_year << "-" << base.end_year << ": " << runs << " parametric trials of "
                << length << " years (seed " << spec.seed << ")\n"
                << "  annual nominal return mean " << short_percent(spec.mean_return) << ", volatility "
                << short_percent(spec.stddev_return) << " (lognormal); assumed inflation "
                << short_percent(spec.inflation) << "\n"
                << fee_line(spec) << "  after tax at the end, in " << base.start_year << " dollars (whole dollars)\n";
      for (const auto& pr : result.plans) {
        if (!pr.own_stock_shares.empty()) {
          std::cout << "  " << pr.name << ": its stock shares by account don't apply here; every account gets the same "
                       "return\n";
        }
      }
      std::size_t width = 8;
      for (const auto& np : plans) width = std::max(width, np.name.size());
      std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << "plan" << std::right
                << "   funded     10th     25th   median     75th     90th  median tax\n";
      for (std::size_t k = 0; k < summary.size(); ++k) {
        const auto& s = summary[k];
        std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << s.name << std::right << ' '
                  << std::setw(8) << share(s.funded, runs) << ' ';
        for (auto m : {s.p10, s.p25, s.p50, s.p75, s.p90}) std::cout << std::setw(8) << whole_dollars(m) << ' ';
        std::cout << std::setw(11) << whole_dollars(s.median_tax) << '\n';
      }
      return 0;
    }
    if (args[0] == "stress" && args.size() >= 4) {
      retiretier::StressSpec spec;
      std::optional<std::string> show;
      bool have_stocks = false, have_inflation = false;
      for (std::size_t i = 4; i < args.size(); i += 2) {
        if (i + 1 >= args.size()) return usage();
        if (args[i] == "--show") {
          show = args[i + 1];
        } else if (!stress_flag(args[i], args[i + 1], spec, have_stocks, have_inflation)) {
          return usage();
        }
      }
      if (!have_stocks || !have_inflation) {
        std::cerr << "error: stress needs --stocks and --inflation\n";
        return 2;
      }
      const auto history = retiretier::load_return_history(args[2]);
      const auto plans = retiretier::plans_from_json(load_plan_doc(args[3], pass_source));
      const auto& base = plans[0].plan;
      const int length = base.end_year - base.start_year + 1;

      if (show) {
        const auto sequences = retiretier::stress_sequences(history, spec, length);
        const auto it = std::find_if(sequences.begin(), sequences.end(),
                                     [&](const retiretier::ReturnSequence& q) { return q.label == *show; });
        if (it == sequences.end()) throw std::invalid_argument("--show: no run " + *show);
        std::cout << "stress run " << it->label << ": history years";
        for (int y : it->years) std::cout << ' ' << y;
        std::cout << "\n" << fee_line(spec);
        for (const auto& np : plans) {
          retiretier::Plan plan = np.plan;
          plan.returns_by_year = retiretier::sequence_returns(history, spec, *it, plan);
          if (spec.historical_inflation) plan.inflation_by_year = retiretier::sequence_inflation(history, *it, plan);
          std::cout << "\n== " << np.name << " ==\n";
          if (const auto own = retiretier::own_stock_shares(plan); !own.empty()) {
            std::cout << "stocks: " << own << "; other accounts, and the return column, " << short_percent(spec.stock_share)
                      << "\n";
          }
          print_plan(plan, retiretier::run_plan(plan, args[1]));
        }
        return 0;
      }

      const auto result = retiretier::run_stress(plans, history, spec, args[1]);
      const std::size_t runs = result.sequences.size();
      const std::string src = std::to_string(history.years.front().year) + "-" +
                              std::to_string(history.years.back().year);
      std::cout << "stress " << base.start_year << "-" << base.end_year << ": ";
      if (spec.method == retiretier::StressSpec::Method::Historical) {
        std::cout << runs << " historical runs of " << length << " years (every window in " << src << ")\n";
      } else {
        std::cout << runs << " bootstrap runs of " << length << " years drawn from " << src << " (seed " << spec.seed
                  << ")\n";
      }
      std::cout << "  " << short_percent(spec.stock_share) << " stocks (S&P 500), the rest 10-year Treasuries, rebalanced "
                   "yearly; cash earns T-bill returns\n"
                << (spec.historical_inflation
                        ? std::string("  returns and inflation as they were each year: spending, the COLA and brackets "
                                      "follow that year's inflation\n")
                        : "  returns are real (net of each year's inflation), then put on " +
                              short_percent(spec.inflation) + " assumed inflation\n")
                << fee_line(spec) << "  after tax at the end, in " << base.start_year
                << " dollars (whole dollars)\n";
      for (const auto& pr : result.plans) {
        if (!pr.own_stock_shares.empty()) {
          std::cout << "  " << pr.name << ": stocks are " << pr.own_stock_shares << "; other accounts "
                    << short_percent(spec.stock_share);
          if (pr.stocks_at_start && pr.stocks_at_end) {
            std::cout << ". Of all the money, " << short_percent(*pr.stocks_at_start) << " is in stocks at the start and "
                      << short_percent(*pr.stocks_at_end) << " at the end (median)";
          }
          std::cout << "\n";
        }
      }
      std::size_t width = 8;
      for (const auto& np : plans) width = std::max(width, np.name.size());
      std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << "plan" << std::right
                << "   funded     10th   median     90th  median tax  worst run";
      if (plans.size() > 1) std::cout << "                beats base";
      std::cout << '\n';
      const auto summary = retiretier::summarize_stress(result);
      for (std::size_t k = 0; k < summary.size(); ++k) {
        const auto& s = summary[k];
        std::cout << "  " << std::left << std::setw(static_cast<int>(width)) << s.name << std::right << ' '
                  << std::setw(8) << share(s.funded, runs) << ' ';
        for (auto m : {s.p10, s.p50, s.p90}) std::cout << std::setw(8) << whole_dollars(m) << ' ';
        std::cout << std::setw(11) << whole_dollars(s.median_tax) << "  " << std::left << std::setw(10)
                  << result.sequences[s.worst].label << std::right << std::setw(9)
                  << whole_dollars(result.plans[k].runs[s.worst].ending_after_tax_real);
        if (s.beats_base) std::cout << std::setw(14) << share(*s.beats_base, runs);
        std::cout << '\n';
      }
      for (const auto& pr : result.plans) {
        std::vector<std::string> short_runs;
        for (std::size_t i = 0; i < runs; ++i) {
          if (pr.runs[i].first_unfunded_year) {
            short_runs.push_back(result.sequences[i].label + " (" + std::to_string(*pr.runs[i].first_unfunded_year) +
                                 ")");
          }
        }
        if (short_runs.empty()) continue;
        std::cout << "  " << pr.name << ": runs short of money (first unfunded year):";
        const std::size_t listed = std::min<std::size_t>(short_runs.size(), 8);
        for (std::size_t i = 0; i < listed; ++i) std::cout << (i ? ", " : " ") << short_runs[i];
        if (short_runs.size() > listed) std::cout << ", and " << short_runs.size() - listed << " more";
        std::cout << '\n';
      }
      for (const auto& s : summary) {
        if (!s.guardrails) continue;
        std::cout << "  " << s.name << ": guardrails cut spending in " << share(s.runs_with_cuts, runs)
                  << " of runs and raised it in " << share(s.runs_with_raises, runs) << "; in " << base.start_year
                  << " dollars, lifetime spending " << whole_dollars(s.median_spending_real) << " (median; "
                  << whole_dollars(s.planned_spending_real) << " as planned), the lowest year "
                  << whole_dollars(s.lowest_spending_p50) << " (median; 10th " << whole_dollars(s.lowest_spending_p10)
                  << ")\n";
      }
      std::cout << "  funded: no year left spending or tax unfunded. median tax: lifetime federal, state and\n"
                   "  IRMAA, nominal. worst run: lowest ending value (then most unfunded). beats base: runs where\n"
                   "  the plan ends above the base plan on the same returns. --show RUN prints a run year by year.\n";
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
