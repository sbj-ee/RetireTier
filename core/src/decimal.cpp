#include "retiretier/decimal.hpp"

#include <stdexcept>
#include <string>

#include "retiretier/int128.hpp"

namespace retiretier {
namespace {
std::int64_t pow10(int n) {
  std::int64_t v = 1;
  for (int i = 0; i < n; ++i) v *= 10;
  return v;
}
}  // namespace

Decimal Decimal::parse(std::string_view text) {
  if (text.empty()) throw std::invalid_argument("empty decimal");
  std::size_t i = 0;
  bool negative = false;
  if (text[0] == '-' || text[0] == '+') {
    negative = text[0] == '-';
    i = 1;
  }
  detail::i128 units = 0;
  int scale = 0;
  bool seen_point = false;
  bool any_digit = false;
  for (; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '.') {
      if (seen_point) throw std::invalid_argument("bad decimal: " + std::string(text));
      seen_point = true;
      continue;
    }
    if (c < '0' || c > '9') throw std::invalid_argument("bad decimal: " + std::string(text));
    any_digit = true;
    units = units * 10 + (c - '0');
    if (seen_point && ++scale > kMaxScale) {
      throw std::invalid_argument("decimal has too many places: " + std::string(text));
    }
    if (units > static_cast<detail::i128>(1) << 62) {
      throw std::out_of_range("decimal too large: " + std::string(text));
    }
  }
  if (!any_digit) throw std::invalid_argument("bad decimal: " + std::string(text));
  return Decimal(static_cast<std::int64_t>(negative ? -units : units), scale);
}

Decimal Decimal::from_units(std::int64_t units, int scale) {
  if (scale < 0 || scale > kMaxScale) throw std::invalid_argument("decimal scale out of range");
  return Decimal(units, scale);
}

std::int64_t Decimal::denominator() const { return pow10(scale_); }

std::string Decimal::to_string() const {
  std::string digits = std::to_string(units_ < 0 ? -units_ : units_);
  if (scale_ > 0) {
    const auto sc = static_cast<std::size_t>(scale_);
    if (digits.size() <= sc) digits.insert(0, sc - digits.size() + 1, '0');
    digits.insert(digits.size() - sc, ".");
  }
  return (units_ < 0 ? "-" : "") + digits;
}

std::strong_ordering Decimal::operator<=>(const Decimal& o) const {
  const detail::i128 a = static_cast<detail::i128>(units_) * o.denominator();
  const detail::i128 b = static_cast<detail::i128>(o.units_) * denominator();
  if (a < b) return std::strong_ordering::less;
  if (a > b) return std::strong_ordering::greater;
  return std::strong_ordering::equal;
}

Money multiply(Money m, const Decimal& rate) {
  const detail::i128 n = static_cast<detail::i128>(m.cents()) * rate.units();
  return Money::from_cents(detail::to_i64(detail::round_div(n, rate.denominator())));
}

Money divide(Money m, const Decimal& divisor) {
  if (divisor.units() <= 0) throw std::invalid_argument("divisor must be positive");
  const detail::i128 n = static_cast<detail::i128>(m.cents()) * divisor.denominator();
  return Money::from_cents(detail::to_i64(detail::round_div(n, divisor.units())));
}

}  // namespace retiretier
