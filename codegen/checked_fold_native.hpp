#pragma once
#include "codegen/native.hpp"
#include "compiler/checked_scalar_fold.hpp"
namespace oresforge {
// Retain the original runtime emitter's admission boundary. In particular,
// a constant division is not permission to admit a formerly rejected IR.
inline std::string emit_folded_runtime_asm(const Program& p, Arch arch) {
  (void)emit_runtime_asm(p,arch);
  return emit_runtime_asm(fold_checked_scalar(p),arch);
}
}
