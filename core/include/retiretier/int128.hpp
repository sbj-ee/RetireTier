#pragma once

#include <cstdint>
#include <limits>
#include <stdexcept>

// 128-bit intermediate arithmetic for exact money math. GCC and Clang both
// provide __int128; __extension__ keeps -Wpedantic quiet about it.
namespace retiretier::detail {
__extension__ typedef __int128 i128;

// Divide n by d (d > 0) and round half away from zero.
inline i128 round_div(i128 n, i128 d) {
  const i128 q = n / d;
  const i128 r = n % d;
  const i128 twice = (r < 0 ? -r : r) * 2;
  if (twice >= d) {
    return n < 0 ? q - 1 : q + 1;
  }
  return q;
}

// Narrow a 128-bit intermediate back to int64, throwing instead of wrapping.
inline std::int64_t to_i64(i128 v) {
  if (v > std::numeric_limits<std::int64_t>::max() || v < std::numeric_limits<std::int64_t>::min()) {
    throw std::overflow_error("money amount out of range");
  }
  return static_cast<std::int64_t>(v);
}
}  // namespace retiretier::detail
