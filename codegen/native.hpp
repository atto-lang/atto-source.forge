#pragma once
#include "compiler/ir.hpp"
#include <string>
#include <string_view>
namespace oresforge {
enum class Arch { X86_64, ARM64 };
Arch parse_arch(std::string_view);
std::string emit_asm(const Program&,Arch);
// Opt-in runtime-argument native lowering. Integer overflow traps (SIGILL or
// SIGTRAP), unlike the checked interpreter which throws a C++ exception.
std::string emit_runtime_asm(const Program&,Arch);
// Stable audited x86-64 stack-slot layout for persistent scalar assembly.
std::string emit_cache_scalar_asm(const Program&);
// Bounded trusted actor leaf, explicit context and result status ABI.
std::string emit_actor_leaf_asm(const Program&,Arch);
// Bounded straight-line multi-block profile; each block precharged.
std::string emit_actor_blocks_asm(const Program&,Arch);
}
