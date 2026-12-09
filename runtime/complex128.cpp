#include "runtime/complex128.hpp"
#include <bit>
#include <stdexcept>

namespace oresforge::runtime {
namespace {
constexpr std::int64_t kExactBinary64Integer = 9'007'199'254'740'992LL;
}
Complex128 complex128_from_i64(std::int64_t value) {
  if (value < -kExactBinary64Integer || value > kExactBinary64Integer)
    throw std::runtime_error("complex128 integer promotion requires the exact binary64 range");
  return {static_cast<double>(value), 0.0};
}
Complex128 complex128_add(Complex128 left, Complex128 right) noexcept {
  return {left.real + right.real, left.imaginary + right.imaginary};
}
Complex128 complex128_subtract(Complex128 left, Complex128 right) noexcept {
  return {left.real - right.real, left.imaginary - right.imaginary};
}
Complex128 complex128_conjugate(Complex128 value) noexcept {
  // Conjugation is a sign-bit operation, including signed zero and NaN payloads.
  return {value.real, std::bit_cast<double>(std::bit_cast<std::uint64_t>(value.imaginary) ^
                                          UINT64_C(0x8000000000000000))};
}
} // namespace oresforge::runtime
