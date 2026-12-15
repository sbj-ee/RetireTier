// tierline-cli: small developer tool for the 0.1.0 engine scaffold.
//   tierline-cli --version
//   tierline-cli validate <rules.json>...
//   tierline-cli tax <rules.json> <single|mfj|mfs|hoh> <taxable-income>
// "tax" uses the rate schedule for the rules file's own jurisdiction
// (federal or Wisconsin). Negative taxable income is an error.
#include <iostream>
#include <string>
#include <vector>

#include "tierline/federal_tax.hpp"
#include "tierline/rules.hpp"
#include "tierline/version.hpp"

namespace {
int usage() {
  std::cerr << "usage:\n"
               "  tierline-cli --version\n"
               "  tierline-cli validate <rules.json>...\n"
               "  tierline-cli tax <rules.json> <single|mfj|mfs|hoh> <taxable-income>\n";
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
