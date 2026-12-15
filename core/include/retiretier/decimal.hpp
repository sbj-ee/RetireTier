#pragma once

#include <compare>
#include <cstdint>
#include <string>
#include <string_view>

#include "retiretier/money.hpp"

namespace retiretier {

// An exact decimal: units / 10^scale. Used for tax rates ("0.0765"),
// RMD divisors ("24.6") and other published non-money numbers. Parsing is
// exact; there is no binary floating point.
class Decimal {
 public:
  static constexpr int kMaxScale = 9;

  constexpr Decimal() = default;
  static Decimal parse(std::string_view text);
  static Decimal from_int(std::int64_t v) { return Decimal(v, 0); }
  // units / 10^scale. Throws std::invalid_argument if scale is outside 0..kMaxScale.
  static Decimal from_units(std::int64_t units, int scale);

  std::int64_t units() const { return units_; }
  int scale() const { return scale_; }
  std::int64_t denominator() const;  // 10^scale
  std::string to_string() const;
  bool is_zero() const { return units_ == 0; }

  std::strong_ordering operator<=>(const Decimal& o) const;
  bool operator==(const Decimal& o) const { return (*this <=> o) == 0; }

 private:
  constexpr Decimal(std::int64_t units, int scale) : units_(units), scale_(scale) {}
  std::int64_t units_ = 0;
  int scale_ = 0;
};

// m * rate, rounded to the cent (half away from zero).
Money multiply(Money m, const Decimal& rate);
// m / divisor, rounded to the cent (half away from zero). divisor must be > 0.
Money divide(Money m, const Decimal& divisor);

}  // namespace retiretier
