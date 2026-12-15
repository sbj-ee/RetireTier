// tierline-cli: small developer tool for the 0.1.0 engine scaffold.
//   tierline-cli --version
//   tierline-cli validate <rules.json>...
//   tierline-cli tax <rules.json> <single|mfj|mfs|hoh|qss> <taxable-income>
//   tierline-cli resolve <rules-dir> <jurisdiction> <year> [--cpi-u R] [--chained-cpi-u R]
//                        [--part-b R] [--awi R]
//     Shows the rules for any year: a published file, or a projection from
//     the latest published year (rates are annual, e.g. 0.025; default 0).
// "tax" uses the rate schedule for the rules file's own jurisdiction
// (federal or Wisconsin). Negative taxable income is an error.
#include <iostream>
#include <string>
#include <vector>

#include "tierline/federal_tax.hpp"
#include "tierline/projection.hpp"
#include "tierline/rules.hpp"
#include "tierline/version.hpp"

namespace {
int usage() {
  std::cerr << "usage:\n"
               "  tierline-cli --version\n"
               "  tierline-cli validate <rules.json>...\n"
               "  tierline-cli tax <rules.json> <single|mfj|mfs|hoh|qss> <taxable-income>\n"
               "  tierline-cli resolve <rules-dir> <jurisdiction> <year> [--cpi-u R] [--chained-cpi-u R]\n"
               "                       [--part-b R] [--awi R]\n";
  return 2;
}
}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  if (args.empty()) return usage();
  try {
    if (args[0] == "--version") {
      std::cout << "tierline " << tierline::kVersion << '\n';
      return 0;
    }
    if (args[0] == "validate" && args.size() >= 2) {
      int failures = 0;
      for (std::size_t i = 1; i < args.size(); ++i) {
        try {
          const auto rs = tierline::RuleSet::load_file(args[i]);
          std::cout << "OK   " << args[i] << " (" << rs.jurisdiction() << ' ' << rs.tax_year() << ", "
                    << rs.status() << ", " << rs.rules().size() << " rules, " << rs.references().size()
                    << " references)\n";
        } catch (const tierline::RulesError& e) {
          ++failures;
          std::cout << "FAIL " << e.what() << '\n';
        }
      }
      return failures == 0 ? 0 : 1;
    }
    if (args[0] == "resolve" && args.size() >= 4 && args.size() % 2 == 0) {
      tierline::ProjectionAssumptions a;
      for (std::size_t i = 4; i < args.size(); i += 2) {
        const auto rate = tierline::Decimal::parse(args[i + 1]);
        if (args[i] == "--cpi-u") {
          a.cpi_u = rate;
        } else if (args[i] == "--chained-cpi-u") {
          a.chained_cpi_u = rate;
        } else if (args[i] == "--part-b") {
          a.part_b_premium = rate;
        } else if (args[i] == "--awi") {
          a.awi = rate;
        } else {
          return usage();
        }
      }
      const auto rs = tierline::resolve_rules(args[1], args[2], std::stoi(args[3]), a);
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
    if (args[0] == "tax" && args.size() == 4) {
      const auto rs = tierline::RuleSet::load_file(args[1]);
      const auto status = tierline::parse_filing_status(args[2]);
      const auto income = tierline::Money::parse(args[3]);
      if (income < tierline::Money{}) {
        std::cerr << "error: taxable income must not be negative (got " << income.to_string() << ")\n";
        return 1;
      }
      tierline::Trace trace;
      const auto tax = tierline::income_tax(tierline::Rules{rs, trace}, status, income);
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
