#include "runtime/complex128.hpp"
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace oresforge::runtime;
static void require(bool ok) { if (!ok) std::abort(); }
int main() {
  constexpr std::int64_t cap = 9007199254740992LL;
  for (std::int64_t x : { -cap, -cap+1, std::int64_t{-1}, std::int64_t{0}, std::int64_t{1}, cap-1, cap }) {
    const auto v=complex128_from_i64(x);
    require(static_cast<std::int64_t>(v.real)==x);
    require(std::bit_cast<std::uint64_t>(v.imaginary)==0);
  }
  for (std::int64_t x : { -cap-1, cap+1, std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max() }) {
    bool denied=false;
    try { (void)complex128_from_i64(x); } catch (const std::runtime_error&) { denied=true; }
    require(denied);
  }
  const auto a=complex128_add({1,2},{3,-4}); require(a.real==4 && a.imaginary==-2);
  const auto b=complex128_subtract({1,2},{3,-4}); require(b.real==-2 && b.imaginary==6);
  for (std::uint64_t bits : {UINT64_C(0),UINT64_C(0x8000000000000000),UINT64_C(0x3ff0000000000000),UINT64_C(0x7ff0000000000000),UINT64_C(0x7ff8000000000042),UINT64_C(0xfff8000000000042)}) {
    const Complex128 v{std::bit_cast<double>(UINT64_C(0x8000000000000000)),std::bit_cast<double>(bits)};
    const auto c=complex128_conjugate(v), d=complex128_conjugate(c);
    require(std::bit_cast<std::uint64_t>(c.real)==UINT64_C(0x8000000000000000));
    require(std::bit_cast<std::uint64_t>(c.imaginary)==(bits^UINT64_C(0x8000000000000000)));
    require(std::bit_cast<std::uint64_t>(d.imaginary)==bits);
  }
  std::cout << "PASS complex128 ABI, promotion and sign-bit conjugation\n";
}
