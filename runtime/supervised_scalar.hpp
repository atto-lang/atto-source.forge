#pragma once
#include "runtime/scalar_actor.hpp"
#include <initializer_list>

namespace oresforge::runtime {
int run_supervised_counter(ScalarActor::FramedInitializer, ScalarActor::FramedHandler,
                           std::initializer_list<std::int64_t> inputs);
// Closed one-shot profile. The trusted host supplies the workers supervisor.
int run_supervised_scalar(ScalarActor::FramedInitializer, ScalarActor::FramedHandler,
                          std::int64_t input, bool serial, unsigned children,
                          unsigned capacity = 2);
}
