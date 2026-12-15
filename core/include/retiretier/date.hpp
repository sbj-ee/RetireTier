#pragma once

#include <compare>
#include <string>
#include <string_view>

namespace retiretier {

struct Date {
  int year = 0;
  int month = 0;  // 1-12
  int day = 0;    // 1-31

  static Date parse(std::string_view iso);  // "YYYY-MM-DD"; validates
  std::string to_string() const;
  auto operator<=>(const Date&) const = default;
};

struct YearMonth {
  int year = 0;
  int month = 0;  // 1-12
  auto operator<=>(const YearMonth&) const = default;
  YearMonth previous() const;
  std::string to_string() const;  // "YYYY-MM"
};

bool is_valid_date(int y, int m, int d);

}  // namespace retiretier
