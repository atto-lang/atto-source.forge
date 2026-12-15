#pragma once
#include "compiler/ir.hpp"
#include "runtime/ActorStackDomain.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>

namespace oresforge::runtime {
// Trusted preverified scalar plan. Owns a private immutable IR snapshot;
// no guest callback can mutate its instruction vector between actor turns.
// Construction may allocate on the host; execute allocates only actor bytes.
class ActorScalarPlan final {
  const Program program_;
  static Program seal(const Program& p) {
    verify(p); // reject oversized/forged IR before copying
    return p;
  }
 public:
  explicit ActorScalarPlan(const Program& p):program_(seal(p)) {}
  ActorScalarPlan(const ActorScalarPlan&)=delete;
  ActorScalarPlan& operator=(const ActorScalarPlan&)=delete;
  ActorScalarPlan(ActorScalarPlan&&)=delete;
  ActorScalarPlan& operator=(ActorScalarPlan&&)=delete;
  [[nodiscard]] std::size_t workspace_bytes() const noexcept {
    return (program_.instructions.size()-1)*sizeof(std::int64_t);
  }
  // Caller must keep the sealed plan alive until the continuation retires.
  // No raw actor byte pointer escapes; arguments are copied before parking.
  std::int64_t execute(ActorStackDomain& actor,std::span<const std::int64_t> args={}) const {
    if(args.size()!=program_.parameter_count)
      throw std::invalid_argument("runtime argument count mismatch");
    std::array<std::int64_t,4> parameters{};
    for(std::size_t i=0;i<args.size();++i) parameters[i]=args[i];
    const auto storage=actor.allocate(workspace_bytes());
    struct Workspace {
      ActorStackDomain& actor;
      ActorHeapHandle handle;
      ~Workspace() noexcept { actor.release(handle); }
    } guard{actor,storage};
    const auto read=[&](int index){
      std::int64_t value=0;
      actor.read(storage,static_cast<std::size_t>(index)*sizeof(value),&value,sizeof(value));
      return value;
    };
    for(std::size_t i=0;i<program_.instructions.size();++i) {
      (void)actor.charge_work(); // pre-admission includes terminal Return
      const auto& ins=program_.instructions[i];
      if(ins.op==Op::Return) return read(ins.a);
      std::int64_t value=0;
      if(ins.op==Op::Constant) value=ins.value;
      else if(ins.op==Op::Parameter) value=parameters[static_cast<std::size_t>(ins.value)];
      else value=evaluate_scalar_binary(ins.op,read(ins.a),read(ins.b));
      actor.write(storage,i*sizeof(value),&value,sizeof(value));
    }
    throw std::logic_error("sealed scalar plan missing Return");
  }
};
} // namespace oresforge::runtime
