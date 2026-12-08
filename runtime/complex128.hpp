#pragma once
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace oresforge::runtime {
// Explicit binary64 pair ABI. Not source/IR lowering or a wire format.
struct Complex128 final {
  double real;
  double imaginary;
};
static_assert(std::numeric_limits<double>::is_iec559 &&
              std::numeric_limits<double>::digits == 53 && sizeof(double) == 8);
static_assert(std::is_standard_layout_v<Complex128>);
static_assert(std::is_trivially_copyable_v<Complex128>);
static_assert(sizeof(Complex128) == 16);
static_assert(alignof(Complex128) == alignof(double));
static_assert(offsetof(Complex128, real) == 0 && offsetof(Complex128, imaginary) == 8);

Complex128 complex128_from_i64(std::int64_t value);
Complex128 complex128_add(Complex128 left, Complex128 right) noexcept;
Complex128 complex128_subtract(Complex128 left, Complex128 right) noexcept;
Complex128 complex128_conjugate(Complex128 value) noexcept;
} // namespace oresforge::runtime
