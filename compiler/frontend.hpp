#pragma once
#include "compiler/ir.hpp"
#include <string_view>
#include <optional>
#include "codegen/native.hpp"
namespace oresforge {
// Bootstrap subset only: pure typed i64 functions, inlined into main().
// No native ABI calls, mutable locals, recursion, control flow, or self-hosting.
Program parse_source(std::string_view source);
// Opt-in scalar profile. The manifest and entry are both caller-selected.
// Exactly one public scalar function may be imported from a second file.
Program parse_project_source(const char* manifest_dir, std::string_view entry);
// Separate opt-in stage-0 runtime ABI profile: main may take 0..4 i64 args.
// Helper function bodies still statically inline; no real call frames yet.
Program parse_runtime_source(std::string_view source);
// One-entry fixed-profile runtime-ABI checked IR and assembly session.
// Exact source may reuse IR across targets; changed source must parse.
// Retained payload <= 4 MiB (not allocator overhead); no JIT or disk cache.
struct IncrementalBuild { std::string assembly; bool reused; };
class IncrementalSession {
  struct Entry { std::string source; Program program; Arch arch; std::string assembly; };
  std::optional<Entry> prior_;
  static constexpr std::size_t max_budget_=4u*1024u*1024u;
  std::size_t budget_=max_budget_;
  std::size_t frontend_runs_=0;
public:
  IncrementalSession() = default;
  explicit IncrementalSession(std::size_t budget);
  std::size_t retained_bytes() const;
  IncrementalBuild build(std::string_view source, Arch arch, bool cold=false);
  std::size_t frontend_runs() const { return frontend_runs_; }
};
}
