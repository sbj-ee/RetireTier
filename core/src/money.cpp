#include "retiretier/money.hpp"

#include <limits>
#include <stdexcept>
#include <string>

#include "retiretier/int128.hpp"

namespace retiretier {

Money Money::parse(std::string_view text) {
  const auto bad = [&](const char* why) {
    return std::invalid_argument(std::string(why) + ": '" + std::string(text) + "'");
  };
  // Surrounding whitespace is ignored; internal whitespace is not allowed.
  std::string_view s = text;
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
  if (s.empty()) throw std::invalid_argument("empty money value");

  // [sign] [$] digits-with-optional-thousands-commas [. up to two digits]
  bool negative = false;
  if (s.front() == '-' || s.front() == '+') {
    negative = s.front() == '-';
    s.remove_prefix(1);
  }
  if (!s.empty() && s.front() == '$') s.remove_prefix(1);

  const std::size_t dot = s.find('.');
  const std::string_view int_part = s.substr(0, dot);
  const std::string_view frac_part = dot == std::string_view::npos ? std::string_view{} : s.substr(dot + 1);
  if (int_part.empty() && frac_part.empty()) throw bad("bad money value");

  // Commas, if any, must separate groups of exactly three digits.
  if (int_part.find(',') != std::string_view::npos) {
    std::size_t group = 0;  // digits since the last comma (or start)
    bool first_group = true;
    for (char c : int_part) {
      if (c == ',') {
        if (group == 0 || (first_group ? group > 3 : group != 3)) throw bad("misplaced thousands separator");
        first_group = false;
        group = 0;
      } else {
        ++group;
      }
    }
    if (group != 3) throw bad("misplaced thousands separator");
  }

  detail::i128 whole = 0;
  for (char c : int_part) {
    if (c == ',') continue;
    if (c < '0' || c > '9') throw bad("bad money value");
    whole = whole * 10 + (c - '0');
    if (whole > std::numeric_limits<std::int64_t>::max() / 100) throw std::out_of_range("money value too large: " + std::string(text));
  }
  if (frac_part.size() > 2) throw bad("money has more than two decimals");
  int frac = 0;
  for (char c : frac_part) {
    if (c < '0' || c > '9') throw bad("bad money value");
    frac = frac * 10 + (c - '0');
  }
  if (frac_part.size() == 1) frac *= 10;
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
  return from_cents(detail::to_i64(detail::round_div(cents_, 100) * 100));
}

}  // namespace retiretier
