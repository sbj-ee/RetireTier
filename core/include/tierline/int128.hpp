#pragma once

// 128-bit intermediate arithmetic for exact money math. GCC and Clang both
// provide __int128; __extension__ keeps -Wpedantic quiet about it.
namespace tierline::detail {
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
}  // namespace tierline::detail
