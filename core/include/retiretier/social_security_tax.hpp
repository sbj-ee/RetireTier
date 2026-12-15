#pragma once

#include "retiretier/filing.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// Inputs follow IRS Pub 915 Worksheet 1.
struct SsTaxInput {
  Money net_benefits;   // line 1: box 5 of all SSA-1099 / RRB-1099
  Money other_income;   // lines 3 + 4 + 5: other income incl. tax-exempt interest
  Money adjustments;    // line 7: Schedule 1 adjustments
  Filing filing;         // base amounts from threshold_column(filing)
};

struct SsTaxResult {
  Money provisional_income;  // line 8 (0 if line 7 >= line 6)
  Money taxable_benefits;    // line 19
};

SsTaxResult taxable_social_security(Rules rules, const SsTaxInput& in);

}  // namespace retiretier
