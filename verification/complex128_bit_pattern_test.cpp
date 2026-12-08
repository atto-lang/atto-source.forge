#include "runtime/complex128.hpp"
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace oresforge::runtime;
static void require(bool ok) { if (!ok) std::abort(); }
static std::uint64_t next(std::uint64_t& s) {
  s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s;
}
int main() {
  std::uint64_t seed = UINT64_C(0x9e3779b97f4a7c15);
  constexpr auto sign = UINT64_C(0x8000000000000000);
  constexpr auto mask = (UINT64_C(1) << 53) - 1;
  auto check = [&](std::uint64_t r, std::uint64_t i) {
    const Complex128 a{std::bit_cast<double>(r), std::bit_cast<double>(i)};
    const auto b = complex128_conjugate(a);
    const auto c = complex128_conjugate(b);
    require(std::bit_cast<std::uint64_t>(b.real) == r);
    require(std::bit_cast<std::uint64_t>(b.imaginary) == (i ^ sign));
    require(std::bit_cast<std::uint64_t>(c.real) == r);
    require(std::bit_cast<std::uint64_t>(c.imaginary) == i);
  };
  for (int n = 0; n < 100000; ++n) {
    const auto r = next(seed), i = next(seed);
    check(r, i);
    // Exercise both signs of an independently generated NaN payload.
    const auto nan = UINT64_C(0x7ff0000000000000) | ((i & UINT64_C(0x000fffffffffffff)) | 1);
    check(r, nan); check(r, nan | sign);
    const auto value = static_cast<std::int64_t>(next(seed) & mask);
    for (auto v : {value, -value}) {
      const auto out = complex128_from_i64(v);
      require(static_cast<std::int64_t>(out.real) == v);
      require(std::bit_cast<std::uint64_t>(out.imaginary) == 0);
    }
  }
  std::cout << "PASS complex128 300000 bit-pattern round trips and 200000 integer promotions\n";
}
