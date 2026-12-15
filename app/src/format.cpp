#include "format.hpp"

#include <cstdint>
#include <string>

namespace retiretier::app {

QString dollars(Money m) {
  const std::int64_t c = m.cents();
  const std::int64_t whole = (c >= 0 ? c + 50 : c - 50) / 100;
  std::string digits = std::to_string(whole < 0 ? -whole : whole);
  for (int i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(static_cast<std::size_t>(i), ",");
  return (whole < 0 ? QStringLiteral("−$") : QStringLiteral("$")) + QString::fromStdString(digits);
}

QString percent(const Decimal& rate) {
  // Basis points of a hundredth: units * 10000 / denominator, half away from zero.
  const std::int64_t n = rate.units() * 10000;
  const std::int64_t den = rate.denominator();
  const std::int64_t bp = (n >= 0 ? n + den / 2 : n - den / 2) / den;
  const std::int64_t a = bp < 0 ? -bp : bp;
  std::string s = std::to_string(a / 100);
  if (a % 100 != 0) {
    std::string frac = std::to_string(a % 100);
    if (frac.size() < 2) frac.insert(0, "0");
    while (frac.back() == '0') frac.pop_back();
    s += "." + frac;
  }
  return QString::fromStdString((bp < 0 ? "-" : "") + s + "%");
}

}  // namespace retiretier::app
