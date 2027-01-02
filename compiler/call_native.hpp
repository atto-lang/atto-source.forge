#pragma once
#include "codegen/native.hpp"
#include "runtime/LeftRightSnapshotV1.h"
#include <memory>
#include <optional>
#include <cstdint>
#include <cstddef>
#include <type_traits>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <map>
#include <utility>
#include <exception>
#include <stdexcept>

namespace oresforge::calls {
// Opt-in, deliberately narrow stage-0 callable language. Distinct from the
// legacy scalar IR; no misleading claims about the general Oreslang ABI.
enum class Kind {
  Constant, Parameter, Add, Sub, Mul, Less, LessEqual, Greater,
  GreaterEqual, Equal, NotEqual, If, Call, Boolean, Not, Ternary, And, Or, BooleanXor, Div, Trap, ResultCall, BindResult, Local, Ok, Some, None, OptionIf, OptionCall, BoolCall, IntegerXor, OptionMatch, OptionPayload, ResultMatch, ResultPayload, BoolIf, IntegerAnd, BoolParameter, ConditionalReturn, BoolConditionalReturn, Remainder, BindInt, IntLocal, Modulus, AddChain, AndChain, BindSeq, ShiftLeft, ShiftLogicalRight, ShiftArithmeticRight, OptionBindInt
};
// Provisional scalar native status ABI. Two INTEGER-class eightbytes on
// SysV x86-64: value in RAX, error code in RDX. No heap allocation.
enum class ArithmeticStatus : std::uint64_t {
  Ok=0, Overflow=65537, DivisionByZero=65538,
  // Provisional native-call inspection effect; not a cross-backend wire ID.
  InvalidShiftDistance=65539
};
struct ArithmeticResult {
  std::int64_t value;
  ArithmeticStatus status;
};
static_assert(std::is_standard_layout_v<ArithmeticResult> &&
              std::is_trivially_copyable_v<ArithmeticResult>);
static_assert(sizeof(ArithmeticResult)==16 && offsetof(ArithmeticResult,status)==8);
// Distinct Option ABI: tag 0=None, 1=Some; value zeroed for None.
struct ScalarOption {
  std::int64_t value;
  std::uint64_t tag;
};
static_assert(std::is_standard_layout_v<ScalarOption> &&
              std::is_trivially_copyable_v<ScalarOption>);
static_assert(sizeof(ScalarOption)==16 && offsetof(ScalarOption,tag)==8);
// Public inspection carrier; not the internal register convention.
// tag is the declared return type's variant (zero for int); effect is
// nonzero only for an escaping ordinary arithmetic error.
struct ScalarOutcome {
  std::int64_t value;
  std::uint64_t tag;
  ArithmeticStatus effect;
};
static_assert(std::is_standard_layout_v<ScalarOutcome> &&
              std::is_trivially_copyable_v<ScalarOutcome>);
static_assert(sizeof(ScalarOutcome)==24 && offsetof(ScalarOutcome,effect)==16);
struct Node {
  Kind kind;
  std::int64_t value = 0;
  std::string name;
  std::vector<int> children;
  int callee = -1;
  // Children are in lexical evaluation order; nonempty map is formal to source.
  std::vector<std::string> actual_labels{};
  std::vector<std::size_t> formal_sources{};
  // Experimental positional call suffix: integer literal actuals, in lexical order.
  std::vector<std::int64_t> trailing_immediates{};
};
enum class IndexLocalKind { Immutable, Mutable, Set };
struct Function {
  std::string name;
  std::vector<std::string> parameters;
  std::vector<Node> nodes;
  int result = -1;
  bool returns_scalar_result = false;
  bool returns_scalar_option = false;
  bool returns_bool = false;
  // Empty is the historical all-int representation; otherwise one type per formal.
  std::vector<bool> boolean_parameters{};
  // Host-only index-root source provenance; never used by guest lowering.
  std::map<int,std::string> index_local_names{};
  std::map<int,IndexLocalKind> index_local_kinds{};
  // Source visibility retained for explicit closed-world optimization.
  bool source_public = false;
  // No value: every path yields the literal 0 and only a statement call
  // (BindInt with value 1) may target this function.
  bool returns_void = false;
};
struct Module {
  std::vector<Function> functions;
  int entry = -1;
};
Module parse(std::string_view source);
// Closed integer AOT profile with an explicit entry ABI and per-invocation fuel.
void verify_direct(const Module&,std::size_t arity=0);
Module parse_direct(std::string_view,std::size_t arity=0);
std::string emit_direct_asm(const Module&,Arch,std::size_t arity=0);
// Experimental compact ordered scalar tree; not selected by ordinary CLI/actor paths.
Module parse_compact_scalar_chains(std::string_view source);
Module parse_index_root(std::string_view source);
Module parse_index_cfg_root(std::string_view source);
void verify(const Module& program);
// Opt-in scalar-only identity forwarding; does not change ordinary emission.
std::size_t elide_identity_wrappers(Module& program);
std::int64_t interpret(const Module& program, std::span<const std::int64_t> args);
// Only the explicitly typed Result<int,Error> entry may use this API.
// A nonzero status is an Err payload, not an escaping ordinary throw.
ArithmeticResult interpret_result(const Module& program, std::span<const std::int64_t> args);
ScalarOption interpret_option(const Module& program, std::span<const std::int64_t> args);
ScalarOutcome interpret_effect(const Module& program, std::span<const std::int64_t> args);
std::string emit_asm(const Module& program, Arch arch);
// Explicit trusted-host zero-argument scalar provider. Host authenticates
// the selected package identity and artifact; this is not package lookup.
std::string emit_qualified_provider_asm(std::string_view source, std::string_view package,
    std::string_view version, std::string_view ns, std::string_view decl, Arch arch);
// Explicit common zero-argument status/out ABI; trusted aligned output pointer.
std::string emit_portable_provider_asm(std::string_view source, std::string_view package,
    std::string_view version, std::string_view ns, std::string_view decl, Arch arch);
// Independently compiled closed consumer, trusted explicit bindings.
std::string emit_qualified_consumer_asm(std::string_view source,std::span<const std::string> bindings,Arch arch);
// Explicit Linux SysV scalar status/out ABI. Trusted valid output pointer,
// zero-argument integer providers only. Status 0 commits; 1/2/3 fail.
std::string emit_portable_provider_asm(std::string_view source,std::string_view package,
    std::string_view version,std::string_view ns,std::string_view decl,Arch arch);
std::string emit_portable_consumer_asm(std::string_view source,std::span<const std::string> bindings,Arch arch);
// Opt-in x86-64 main():int artifact. Its only public entry takes
// (ScalarOutcome* out, uintptr_t trusted_usable_stack_floor), returns 0 on
// execution or 1 on stack admission denial (out unchanged). Host must supply
// the real current carrier's floor and reserve; this is not OS isolation.
std::string emit_stack_guarded_asm(const Module& program, Arch arch);
// Trusted host-only assembler adapter; must deterministically assemble the
// supplied exact x86-64 assembly with immutable toolchain/options. No guest
// authority. All objects must be linked together; no persistent storage.
// Current checked source to canonical exact assembly partitions (host only).
std::vector<std::string> plan_linked_partitions(std::string_view source);
struct ObjectGeneration {
  std::vector<std::vector<std::uint8_t>> objects;
  std::size_t compiled=0,reused=0;
  bool retained=false;
};
// Read-only successful-build receipt, not the cache itself. A generation
// counts successful builds, including warm hits. No borrowed guest pointers.
struct BuildMetadata {
  std::uint64_t generation=0, compiled=0, reused=0, retained=0, partitions=0;
  bool operator==(const BuildMetadata&) const = default;
};
class LinkedObjectObservation final {
  friend class LinkedObjectSession;
  using Store=oreslang::LeftRightSnapshotV1<BuildMetadata,2>;
  mutable Store store_{BuildMetadata{}};
  std::uint64_t generation_=0; // one session writer only
  void prepare() {
    if(generation_==UINT64_MAX)throw std::runtime_error("E_FORGE_OBJECT: observation exhausted");
    const auto step=store_.try_step();
    if(step!=Store::Step::idle&&step!=Store::Step::repaired)
      throw std::runtime_error("E_FORGE_OBJECT: observation repair pending");
  }
  void commit(const ObjectGeneration& result) noexcept {
    static_assert(sizeof(std::size_t)<=sizeof(std::uint64_t));
    const BuildMetadata next{generation_+1,result.compiled,result.reused,
      result.retained?1u:0u,result.objects.size()};
    // Only the session owns the writer; prepare has completed prior repair.
    if(store_.try_publish(next)!=Store::Publish::published)std::terminate();
    ++generation_;
  }
public:
  // Two trusted slots. Failure means collision/exhaustion, never a partial view.
  std::optional<BuildMetadata> read(std::size_t slot) const noexcept {return store_.try_read(slot);}
};
class LinkedObjectSession {
  using Assembler=std::function<std::vector<std::uint8_t>(std::string_view)>;
  using Validator=std::function<void(const ObjectGeneration&)>;
  Assembler assemble_;
  ObjectGeneration build_impl(std::string_view source,bool cold,const Validator& validate);
  bool building_=false;
  std::shared_ptr<LinkedObjectObservation> observation_;
  std::map<std::string,std::vector<std::uint8_t>> prior_;
public:
  explicit LinkedObjectSession(Assembler assembler,bool observe=false):assemble_(std::move(assembler)),
    observation_(observe?std::make_shared<LinkedObjectObservation>():nullptr){
    if(!assemble_)throw std::invalid_argument("assembler required");
  }
  // Copy the read-only handle on the session owner thread before sharing it.
  std::shared_ptr<const LinkedObjectObservation> observation() const noexcept {return observation_;}
  LinkedObjectSession(const LinkedObjectSession&)=delete;
  LinkedObjectSession& operator=(const LinkedObjectSession&)=delete;
  ObjectGeneration build(std::string_view source,bool cold=false);
  // Single-threaded trusted host validation, including linking if required.
  // Failure preserves the previous generation; no reentrant builds.
  ObjectGeneration build_checked(std::string_view source,const Validator& validate,bool cold=false);
};
std::string emit_actor_conditional_asm(const Module& program, Arch arch);
}
