#pragma once
#include <string_view>

// Import-free primitive spellings (atto-spec automatic-prelude-v1). Frontends
// resolve them where a token is read, so every later comparison, reserved-word
// check and type identity sees one spelling per primitive. Forge source uses
// `int` and `bool` as the spellings of the i64 and bool identities.
namespace atto::forge {
struct PrimitiveSpelling { std::string_view source, resolved; };
inline constexpr PrimitiveSpelling primitive_spellings[] = {
  {"int8","i8"},{"int16","i16"},{"int32","i32"},{"i64","int"},{"int64","int"},
  {"uint8","u8"},{"uint16","u16"},{"uint32","u32"},{"uint","u64"},{"uint64","u64"},
  {"boolean","bool"}};

// Exact and case-sensitive: Int32 and int_32 are ordinary names.
[[nodiscard]] constexpr std::string_view resolve_primitive(std::string_view word) {
  for (const auto& entry : primitive_spellings)
    if (word == entry.source) return entry.resolved;
  return word;
}
// A name after `.` is a qualified member and keeps its own spelling.
[[nodiscard]] constexpr std::string_view resolve_type_word(std::string_view word, bool after_dot) {
  return after_dot ? word : resolve_primitive(word);
}
// Primitive names can never be bound by a declaration, on any profile.
[[nodiscard]] constexpr bool primitive_name(std::string_view word) {
  const auto n = resolve_primitive(word);
  for (std::string_view p : {"bool","int","i8","i16","i32","u8","u16","u32","u64"})
    if (n == p) return true;
  return false;
}
// Sized primitives that a profile may not lower yet but still may not rebind.
[[nodiscard]] constexpr bool sized_primitive_name(std::string_view word) {
  const auto n = resolve_primitive(word);
  return n != "int" && n != "bool" && primitive_name(n);
}
}  // namespace atto::forge
