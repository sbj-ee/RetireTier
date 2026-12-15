#pragma once

#include <compare>
#include <cstdint>
#include <string>
#include <string_view>

namespace tierline {

// Money is a signed count of US cents. There is no floating point anywhere
// in the money path; every rounding step is explicit (half away from zero).
class Money {
 public:
  constexpr Money() = default;

  static constexpr Money from_cents(std::int64_t cents) {
    Money m;
    m.cents_ = cents;
    return m;
  }
  static constexpr Money dollars(std::int64_t whole_dollars) {
    return from_cents(whole_dollars * 100);
  }
  // Parses "1234", "1234.5", "1234.56", "-0.07", optionally with a leading
  // "$" and thousands commas. More than two decimal places is an error.
  static Money parse(std::string_view text);

  constexpr std::int64_t cents() const { return cents_; }
  std::string to_string() const;  // "1234.56" / "-0.07"

  Money round_to_dollar() const;  // half away from zero

  constexpr Money operator-() const { return from_cents(-cents_); }
  constexpr Money operator+(Money o) const { return from_cents(cents_ + o.cents_); }
  constexpr Money operator-(Money o) const { return from_cents(cents_ - o.cents_); }
  constexpr Money& operator+=(Money o) {
    cents_ += o.cents_;
    return *this;
  }
  constexpr Money& operator-=(Money o) {
    cents_ -= o.cents_;
    return *this;
  }
  constexpr Money operator*(std::int64_t k) const { return from_cents(cents_ * k); }

  constexpr auto operator<=>(const Money&) const = default;

 private:
  std::int64_t cents_ = 0;
};

constexpr Money min(Money a, Money b) { return a < b ? a : b; }
constexpr Money max(Money a, Money b) { return a < b ? b : a; }

}  // namespace tierline
