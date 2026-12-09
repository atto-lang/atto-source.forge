#pragma once
#include "compiler/source_exports_v1.hpp"
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>
namespace oresforge {
enum class Op { Constant, Parameter, Add, Sub, Mul, Div, Return };
struct Instruction {
  Op op;
  std::int64_t value = 0;
  int a = -1;
  int b = -1;
  bool operator==(const Instruction&) const = default;
};
struct Program {
  std::vector<Instruction> instructions;
  // Stage-0 native ABI: up to four signed i64 arguments, in source order.
  std::size_t parameter_count = 0;
  // Source metadata only, never a linker or runtime-entry grant.
  std::vector<SourceExportBinding> source_export_bindings = {};
  bool operator==(const Program&) const = default;
};
void verify(const Program&);
// Checked shared scalar semantics for trusted execution engines.
std::int64_t evaluate_scalar_binary(Op,std::int64_t,std::int64_t);
std::int64_t interpret(const Program&);
std::int64_t interpret(const Program&,std::span<const std::int64_t> args);
// Host diagnostic hook for bounded straight-line IR (not suspend-safe actor execution).
std::int64_t interpret_metered(const Program&,std::span<const std::int64_t> args,
    const std::function<void(std::uint64_t,bool)>& on_checkpoint);
// Trusted pre-instruction hook; includes terminal Return, unlike diagnostic metering.
std::int64_t interpret_precharged(const Program&,std::span<const std::int64_t>,
    const std::function<void()>& before_instruction);
std::string dump_ir(const Program&);
}
