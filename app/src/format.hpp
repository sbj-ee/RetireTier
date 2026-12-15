#pragma once

#include <QString>

#include "retiretier/decimal.hpp"
#include "retiretier/money.hpp"

namespace retiretier::app {

// Whole dollars with thousands separators, half away from zero: "$1,234",
// "−$56" (a true minus sign), "$0".
QString dollars(Money m);

// A rate as a percentage without trailing zeros: 0.025 -> "2.5%".
QString percent(const Decimal& rate);

}  // namespace retiretier::app
