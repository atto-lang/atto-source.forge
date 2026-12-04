#pragma once
#include <array>

namespace oresforge::calls {
// Pure compile-time predicate for the bounded closed scalar status lane.
// A later verifier still checks every admitted operand, type and tree edge.
template<class K>
constexpr bool closed_trap_status_kind(K k) noexcept {
  switch (k) {
    case K::Constant: case K::Parameter: case K::BoolParameter:
    case K::Boolean: case K::Not: case K::And: case K::Or: case K::BooleanXor:
    case K::Add: case K::Sub: case K::Mul: case K::Div:
    case K::Remainder: case K::Modulus: case K::IntegerXor: case K::IntegerAnd:
    case K::Less: case K::LessEqual: case K::Greater: case K::GreaterEqual:
    case K::Equal: case K::NotEqual:
    case K::If: case K::Ternary:
    case K::Some: case K::None: case K::OptionIf:
      return true;
    default: return false;
  }
}
// OptionMatch children are subject, Some arm, None arm. Neither branch
// duplicates the initializer, and the opposite arm must remain lazy.
constexpr std::array<int,3> trap_status_match_children(
    int subject, int yes, int no, bool wants_ok) noexcept {
  return {subject, wants_ok ? yes : no, wants_ok ? no : yes};
}
} // namespace oresforge::calls
