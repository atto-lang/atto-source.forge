// Optional scalar-only check tool. Build with -std=c++20 -Iinclude -lcrypto.
// Arguments are the declared compiler revision and logical unit. Read source on stdin.
#include "atto/scalar_parser.hpp"
#include <openssl/evp.h>
#include <array>
#include <iostream>

namespace {
using namespace atto::forge::scalar;
// Generated subset of atto-common-source diagnostics.hpp
inline constexpr char W_REDUNDANT_VAL_MUT[] = "W_REDUNDANT_VAL_MUT";
inline constexpr char ICE_INVALID_IR[] = "ICE_INVALID_IR";

bool valid_unit(std::string_view unit) {
  if (unit.empty() || unit.size() > 512 || !unit.ends_with(".atto") ||
      unit.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./")
          != std::string_view::npos) return false;
  for (;;) {
    const auto end = unit.find('/');
    const auto part = unit.substr(0, end);
    if (part.empty() || part == "." || part == "..") return false;
    if (end == std::string_view::npos) return true;
    unit.remove_prefix(end + 1);
  }
}

// Only internal constants and decimal integers are interpolated here.
std::string item(std::string_view code, std::string_view severity, std::string_view message,
                 std::string_view position = "null") {
  const auto precision = position == "null" ? "unknown" : "compiler_reported_start";
  return "{\"code\":\"" + std::string(code) + "\",\"severity\":\"" + std::string(severity) +
         "\",\"message\":\"" + std::string(message) + "\",\"position\":" + std::string(position) +
         ",\"precision\":\"" + precision +
         "\",\"expected\":null,\"actual\":null,\"fixes\":[],\"rule\":null}";
}

std::string warning_position(std::string_view src, std::size_t offset) {
  if (offset >= src.size() || src.substr(offset, 3) != "mut") return "null";
  std::size_t line = 1, col = 1;
  for (unsigned char c : src.substr(0, offset)) {
    if (c == '\n') { ++line; col = 1; }
    else if (c < 128) ++col;
    else return "null"; // Never label a UTF-8 byte offset as a character column.
  }
  return "{\"line\":" + std::to_string(line) + ",\"col\":" + std::to_string(col) + "}";
}
}

int main(int argc, char** argv) {
  if (argc != 3 || !valid_unit(argv[2])) return 2;
  const std::string_view revision(argv[1]);
  if (revision.size() != 40 || revision.find_first_not_of("0123456789abcdef") != revision.npos ||
      revision.find_first_not_of('0') == revision.npos) return 2;
  std::array<char, max_source_bytes + 1> input{};
  std::cin.read(input.data(), input.size());
  if (std::cin.bad() || !std::cin.eof() || std::cin.gcount() > static_cast<std::streamsize>(max_source_bytes))
    return 2;
  const std::string_view src(input.data(), static_cast<std::size_t>(std::cin.gcount()));
  std::array<unsigned char,32> hash{};
  unsigned size = 0;
  if (!EVP_Digest(src.data(), src.size(), hash.data(), &size, EVP_sha256(), nullptr) ||
      size != hash.size()) return 2;
  std::string digest;
  for (auto b : hash) {
    constexpr auto hex = "0123456789abcdef";
    digest += hex[b >> 4];
    digest += hex[b & 15];
  }
  const auto parsed = parse_source(src);
  const bool accepted = parsed.ok() && validate_ast(parsed);
  if (parsed.redundant_mut_offsets.size() + !accepted > 128) return 2;
  std::string items;
  for (auto offset : parsed.redundant_mut_offsets) {
    if (!items.empty()) items += ',';
    items += item(W_REDUNDANT_VAL_MUT, "warning", "val already implies const mut",
                  warning_position(src, offset));
  }
  if (!accepted) {
    if (!items.empty()) items += ',';
    if (parsed.ok()) items += item(ICE_INVALID_IR, "internal_error", "Scalar AST rejected");
    else {
      const auto code = parse_error_name(parsed.error);
      if (!code.starts_with("E_")) return 2; // No invented mapping for legacy non-bank errors.
      items += item(code, "error", code);
    }
  }
  std::cout << "{\"schema\":\"atto-compiler-diagnostics-v3\",\"unit\":\"" << argv[2]
            << "\",\"source_sha256\":\"" << digest
            << "\",\"compiler\":\"forge-scalar\",\"compiler_version\":\"diagnostics-v3\",\"compiler_git_sha\":\""
            << revision << "\",\"backend\":\"forge\",\"target\":\"scalar\",\"outcome\":\""
            << (accepted ? "accepted" : "rejected") << "\",\"diagnostics\":[" << items
            << "],\"profile_compliance\":\"NOT_VERIFIED\"}\n" << std::flush;
  if (!std::cout) return 2;
  return accepted ? 0 : 1;
}
