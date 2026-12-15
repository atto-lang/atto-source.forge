#pragma once
#include "compiler/ir.hpp"
#include <optional>
#include <stdexcept>
namespace oresforge {
// Offline, straight-line, unmetered scalar optimization only. Preserve
// instruction order and all failing operations, including unused values.
// Never use this pass on precharged/observational execution paths.
inline Program fold_checked_scalar(const Program& input) {
  verify(input);
  Program output=input;
  std::vector<std::optional<std::int64_t>> known(input.instructions.size());
  for (std::size_t i=0; i<input.instructions.size(); ++i) {
    auto& ins=output.instructions[i];
    if (ins.op==Op::Constant) { known[i]=ins.value; continue; }
    if (ins.op==Op::Parameter || ins.op==Op::Return) continue;
    const auto& a=known[static_cast<std::size_t>(ins.a)];
    const auto& b=known[static_cast<std::size_t>(ins.b)];
    if (!a || !b) continue;
    try {
      const auto value=evaluate_scalar_binary(ins.op,*a,*b);
      ins=Instruction{Op::Constant,value};
      known[i]=value;
    } catch (const std::runtime_error&) {
      // A checked failure must still occur at its original position.
    }
  }
  verify(output);
  return output;
}
}
