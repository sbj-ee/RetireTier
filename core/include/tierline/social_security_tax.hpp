#pragma once

#include "tierline/money.hpp"
#include "tierline/rules.hpp"

namespace tierline {

enum class SsFiling { Individual, Joint, SeparateLivedWithSpouse };

// Inputs follow IRS Pub 915 Worksheet 1.
struct SsTaxInput {
  Money net_benefits;   // line 1: box 5 of all SSA-1099 / RRB-1099
  Money other_income;   // lines 3 + 4 + 5: other income incl. tax-exempt interest
  Money adjustments;    // line 7: Schedule 1 adjustments
  SsFiling filing = SsFiling::Joint;
};

struct SsTaxResult {
  Money provisional_income;  // line 8 (0 if line 7 >= line 6)
  Money taxable_benefits;    // line 19
};

SsTaxResult taxable_social_security(const RuleSet& rules, const SsTaxInput& in);

}  // namespace tierline
