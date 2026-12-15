#include "tierline/money.hpp"

#include <limits>
#include <stdexcept>
#include <string>

#include "tierline/int128.hpp"

namespace tierline {

Money Money::parse(std::string_view text) {
  std::string s;
  s.reserve(text.size());
  for (char c : text) {
    if (c == ',' || c == '$' || c == ' ') continue;
    s.push_back(c);
  }
  if (s.empty()) throw std::invalid_argument("empty money value");
  bool negative = false;
  std::size_t i = 0;
  if (s[0] == '-' || s[0] == '+') {
    negative = s[0] == '-';
    i = 1;
  }
  detail::i128 whole = 0;
  bool any_digit = false;
  for (; i < s.size() && s[i] != '.'; ++i) {
    if (s[i] < '0' || s[i] > '9') throw std::invalid_argument("bad money value: " + std::string(text));
    whole = whole * 10 + (s[i] - '0');
    any_digit = true;
    if (whole > std::numeric_limits<std::int64_t>::max() / 100) {
      throw std::out_of_range("money value too large: " + std::string(text));
    }
  }
  int frac = 0;
  int frac_digits = 0;
  if (i < s.size()) {
    ++i;  // skip '.'
    for (; i < s.size(); ++i) {
      if (s[i] < '0' || s[i] > '9') throw std::invalid_argument("bad money value: " + std::string(text));
      if (++frac_digits > 2) throw std::invalid_argument("money has more than two decimals: " + std::string(text));
      frac = frac * 10 + (s[i] - '0');
      any_digit = true;
    }
  }
  if (!any_digit) throw std::invalid_argument("bad money value: " + std::string(text));
  if (frac_digits == 1) frac *= 10;
  const detail::i128 cents = whole * 100 + frac;
  return from_cents(static_cast<std::int64_t>(negative ? -cents : cents));
}

std::string Money::to_string() const {
  const bool negative = cents_ < 0;
  // Avoid overflow on INT64_MIN by working in i128.
  detail::i128 v = cents_;
  if (negative) v = -v;
  const auto whole = static_cast<unsigned long long>(v / 100);
  const auto frac = static_cast<unsigned>(v % 100);
  std::string out = negative ? "-" : "";
  out += std::to_string(whole);
  out += '.';
  out += static_cast<char>('0' + frac / 10);
  out += static_cast<char>('0' + frac % 10);
  return out;
}

Money Money::round_to_dollar() const {
  return from_cents(static_cast<std::int64_t>(detail::round_div(cents_, 100) * 100));
}

}  // namespace tierline
