#pragma once

#include <string>
#include <vector>

#include "tierline/decimal.hpp"
#include "tierline/money.hpp"
#include "tierline/rules.hpp"

namespace tierline {

enum class FilingStatus { Single, MarriedJoint, MarriedSeparate, HeadOfHousehold };

// "single", "mfj", "mfs", "hoh" - the suffix used in rule ids.
std::string status_key(FilingStatus s);
FilingStatus parse_filing_status(const std::string& key);

struct Bracket {
  Money start;   // taxable income at which this rate begins
  Decimal rate;  // marginal rate
};
using Schedule = std::vector<Bracket>;

// Reads a bracket table rule: [{"over": "0", "rate": "0.10"}, ...].
Schedule schedule_from_rule(const RuleSet& rules, const std::string& rule_id);

// Exact tax from a rate schedule, rounded once to the cent.
Money tax_from_schedule(Money taxable_income, const Schedule& schedule);
// Tax owed on income exactly at the start of bracket i (the "$X plus" base
// amount published in a rate schedule).
Money bracket_base_amount(const Schedule& schedule, std::size_t i);

// IRS Tax Table method for taxable income under $100,000: tax on the
// midpoint of the table row, rounded to whole dollars. Rows are $0-$5,
// $5-$15, $15-$25, then $25 wide to $3,000, then $50 wide.
Money tax_table_amount(Money taxable_income, const Schedule& schedule);

// Regular federal income tax on ordinary taxable income using
// fed.brackets.<status>. (No preferential capital-gain rates yet.)
// Throws std::invalid_argument if taxable_income is negative: callers must
// clamp at zero themselves, so a negative value is never silently taxed as $0.
Money federal_income_tax(const RuleSet& rules, FilingStatus status, Money taxable_income);

// Basic standard deduction plus the additional amount for each spouse/
// filer who is 65+ or blind (count of such boxes checked: at most 2 for
// single / head of household, 4 for married statuses).
Money standard_deduction(const RuleSet& rules, FilingStatus status, int aged_or_blind_boxes);

// Generic state bracket tax (Wisconsin uses this with wi.brackets.*).
// Throws std::invalid_argument if taxable_income is negative.
Money state_tax_from_rule(const RuleSet& rules, const std::string& rule_id, Money taxable_income);

// Rule id of the rate schedule for a jurisdiction and filing status:
// "fed.brackets.<status>" for us-federal, "wi.brackets.<status>" for us-wi.
// Throws RulesError for a jurisdiction with no known schedule prefix.
std::string bracket_rule_id(const RuleSet& rules, FilingStatus status);

// Income tax from the rate schedule that belongs to the rule set's own
// jurisdiction (federal or Wisconsin). Throws std::invalid_argument for
// negative taxable income and RulesError for an unsupported jurisdiction.
Money income_tax(const RuleSet& rules, FilingStatus status, Money taxable_income);

}  // namespace tierline
