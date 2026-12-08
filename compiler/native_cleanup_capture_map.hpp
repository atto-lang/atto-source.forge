#pragma once
#include "../shared/oreslang/runtime/CleanupCaptureMap.hpp"

namespace oresforge::calls::stack_envelope {
// Compiler-facing spelling of the canonical shared cleanup ordinal arithmetic.
using CleanupCaptureMap = ::oreslang::runtime::CleanupCaptureMap;
} // namespace oresforge::calls::stack_envelope
