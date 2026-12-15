#include "retiretier/date.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>

namespace retiretier {

bool is_valid_date(int y, int m, int d) {
  if (y < 1800 || y > 2300 || m < 1 || m > 12 || d < 1) return false;
  static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int dim = kDays[m - 1];
  const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  if (m == 2 && leap) dim = 29;
  return d <= dim;
}

Date Date::parse(std::string_view iso) {
  auto digits = [&](std::size_t pos, std::size_t len) {
    int v = 0;
    for (std::size_t i = pos; i < pos + len; ++i) {
      const char c = iso[i];
      if (c < '0' || c > '9') throw std::invalid_argument("bad date: " + std::string(iso));
      v = v * 10 + (c - '0');
    }
    return v;
  };
  if (iso.size() != 10 || iso[4] != '-' || iso[7] != '-') {
    throw std::invalid_argument("bad date (want YYYY-MM-DD): " + std::string(iso));
  }
  Date d{digits(0, 4), digits(5, 2), digits(8, 2)};
  if (!is_valid_date(d.year, d.month, d.day)) throw std::invalid_argument("invalid date: " + std::string(iso));
  return d;
}

std::string Date::to_string() const {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%04d-%02d-%02d", year, month, day);
  return buf;
}

YearMonth YearMonth::previous() const {
  return month == 1 ? YearMonth{year - 1, 12} : YearMonth{year, month - 1};
}

std::string YearMonth::to_string() const {
  char buf[12];
  std::snprintf(buf, sizeof buf, "%04d-%02d", year, month);
  return buf;
}

}  // namespace retiretier
