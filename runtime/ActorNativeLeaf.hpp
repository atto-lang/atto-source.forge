#pragma once
#include "runtime/ActorStackDomain.hpp"
#include <cstdint>

namespace oresforge::runtime {
// Trusted host ABI helper. The linked host exports oresforge_actor_admit_work
// and delegates here. The context must designate a live ActorStackDomain.
// Native code is not an untrusted memory or capability boundary.
enum class ActorLeafStatus : int { Success=0, Denied=1, Overflow=2, Invalid=3 };
[[nodiscard]] inline ActorLeafStatus admit_native_leaf_work(
    ActorStackDomain* actor,std::uint64_t weight) noexcept {
  if(!actor || !weight || weight>128) return ActorLeafStatus::Invalid;
  try {
    (void)actor->charge_work(weight);
    return ActorLeafStatus::Success;
  } catch(...) {
    return ActorLeafStatus::Denied; // never unwind through generated assembly
  }
}
} // namespace oresforge::runtime
