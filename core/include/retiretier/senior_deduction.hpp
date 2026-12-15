#pragma once

#include "retiretier/filing.hpp"
#include "retiretier/money.hpp"
#include "retiretier/rules.hpp"

namespace retiretier {

// The temporary deduction for seniors, IRC 151(d)(5)(C) (P.L. 119-21
// sec. 70103), tax years 2025-2028. Taken on Schedule 1-A whether the
// household itemizes or takes the standard deduction.
//
//   - $6,000 for each qualified individual: the taxpayer, and on a joint
//     return the spouse, who attained 65 before the close of the year
//     (see attained_age_by_year_end).
//   - Each $6,000 is reduced (not below zero) by 6% of MAGI over $75,000
//     ($150,000 on a joint return), so it is gone at $175,000 / $250,000.
//   - A married taxpayer must file jointly: married filing separately gets $0.
//   - Each qualified individual needs a valid SSN on the return (assumed).
//
// `magi` is this deduction's own MAGI: AGI plus amounts excluded under IRC
// 911, 931 and 933. It is not the IRMAA MAGI.
//
// qualified_individuals must be 0-2 for a joint return and 0-1 otherwise.
// Returns $0 in a year where the rules have expired (effective_through has
// passed); throws RulesError if the rule set simply lacks the rules.
Money senior_deduction(Rules rules, const Filing& filing, int qualified_individuals, Money magi);

}  // namespace retiretier
