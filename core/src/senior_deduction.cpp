#include "retiretier/senior_deduction.hpp"

#include <stdexcept>
#include <string>

#include "retiretier/decimal.hpp"

namespace retiretier {

Money senior_deduction(Rules rules, const Filing& filing, int qualified_individuals, Money magi) {
  (void)threshold_column(filing);  // validates the filing
  const int max = filing.status == FilingStatus::MarriedJoint ? 2 : 1;
  if (qualified_individuals < 0 || qualified_individuals > max) {
    throw std::invalid_argument("qualified_individuals must be 0-" + std::to_string(max) + " for " +
                                status_key(filing.status));
  }
  const std::string amount_id = "fed.senior_deduction.amount";
  if (!rules.has(amount_id) && rules.expired(amount_id)) return Money{};  // sunset passed
  const Money per_person = rules.money(amount_id);
  const Money threshold = rules.money(filing.status == FilingStatus::MarriedJoint
                                          ? "fed.senior_deduction.phaseout_threshold.joint"
                                          : "fed.senior_deduction.phaseout_threshold.other");
  const Decimal rate = rules.decimal("fed.senior_deduction.phaseout_rate");
  if (filing.status == FilingStatus::MarriedSeparate || qualified_individuals == 0) return Money{};

  const Money excess = magi > threshold ? magi - threshold : Money{};
  const Money reduced = per_person - multiply(excess, rate);
  return (reduced > Money{} ? reduced : Money{}) * qualified_individuals;
}

}  // namespace retiretier
