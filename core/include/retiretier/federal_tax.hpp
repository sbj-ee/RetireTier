#pragma once

#include <string>
#include <vector>

#include "retiretier/decimal.hpp"
#include "retiretier/filing.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// The federal rule-id suffix for a filing status. A qualifying surviving
// spouse uses the married-filing-jointly brackets and standard deduction,
// so "qss" maps to "mfj"; the others map to themselves.
std::string federal_status_key(FilingStatus s);

// Bracket and Schedule are defined in rules.hpp, which parses rate
// schedules when a rule set is built.

// Reads a bracket table rule: [{"over": "0", "rate": "0.10"}, ...].
Schedule schedule_from_rule(Rules rules, const std::string& rule_id);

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
// fed.brackets.<status>. Ordinary rates only: federal_household_tax applies
// the capital gain rates to qualified dividends and long-term gains.
// Throws std::invalid_argument if taxable_income is negative: callers must
// clamp at zero themselves, so a negative value is never silently taxed as $0.
Money federal_income_tax(Rules rules, FilingStatus status, Money taxable_income);

// Basic standard deduction plus the additional amount for each spouse/
// filer who is 65+ or blind (count of such boxes checked: at most 2 for
// single, head of household and qualifying surviving spouse; 4 for married
// statuses). Single and head of household get the unmarried additional
// amount; married and qualifying surviving spouse get the married amount.
Money standard_deduction(Rules rules, FilingStatus status, int aged_or_blind_boxes);

// Generic state bracket tax (Wisconsin uses this with wi.brackets.*).
// Throws std::invalid_argument if taxable_income is negative.
Money state_tax_from_rule(Rules rules, const std::string& rule_id, Money taxable_income);

// Rule id of the rate schedule for a jurisdiction and filing status:
// "fed.brackets.<status>" for us-federal (qss uses mfj), "wi.brackets.<status>"
// for us-wi. Wisconsin has no qualifying surviving spouse status, so qss is
// a RulesError there (the household must choose single or head of
// household). Throws RulesError for a jurisdiction with no known prefix.
std::string bracket_rule_id(Rules rules, FilingStatus status);

// Income tax from the rate schedule that belongs to the rule set's own
// jurisdiction (federal or Wisconsin). Throws std::invalid_argument for
// negative taxable income and RulesError for an unsupported jurisdiction.
Money income_tax(Rules rules, FilingStatus status, Money taxable_income);

// Employee FICA payroll taxes on working-year gross wages (pre-tax 401(k)
// deferrals do not reduce FICA wages, IRC 3121(v)(1)(A)):
//   - OASDI (Social Security): 6.2% per person up to ss.max_taxable_earnings
//   - Medicare (HI): 1.45% on all wages (uncapped)
//   - Additional Medicare Tax (Form 8959): 0.9% on combined household wages
//     over the statutory filing-status threshold ($250k MFJ, $125k MFS,
//     $200k Single/HoH/QSS).
struct PayrollTax {
  Money oasdi;
  Money medicare;
  Money additional_medicare;
  Money total() const { return oasdi + medicare + additional_medicare; }
};

PayrollTax payroll_tax(Rules federal_rules, FilingStatus status, const std::vector<Money>& person_wages);

}  // namespace retiretier
