// Deliberately compile using only the repository-root include directory.
#include "include/atto/decimal_i64.hpp"
#include <limits>

using namespace atto::forge;
static_assert(parse_decimal_i64("9223372036854775807") == std::numeric_limits<i64>::max());
static_assert(parse_decimal_i64("-9223372036854775808") == std::numeric_limits<i64>::min());
static_assert(!parse_decimal_i64("9223372036854775808"));
static_assert(!parse_decimal_i64("-9223372036854775809"));
static_assert(!parse_decimal_i64("1_0"));
static_assert(!parse_decimal_i64("+"));

int main() {
    auto digits = source_decimal_digits("-9_223_372_036_854_775_808");
    if (!digits || parse_decimal_i64(*digits) != std::numeric_limits<i64>::min()) return 1;
    if (source_decimal_digits("1__0") || source_decimal_digits("1_") || source_decimal_digits("_1")) return 2;
    return 0;
}
