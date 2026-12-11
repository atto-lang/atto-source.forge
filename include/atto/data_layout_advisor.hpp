#pragma once

#include <algorithm>
#include <bit>
#include <limits>
#include <cstdint>
#include <optional>

namespace atto::forge::layout_advisor {

// This module chooses a candidate physical layout for a future compilation.
// It does not allocate memory, rewrite live objects, authorize aliasing, or
// guarantee that a candidate will be faster on a particular workload.
enum class Kind { aos, soa, aosoa };
enum class Contract { infer, fixed_aos, fixed_soa, fixed_aosoa };
enum class Reason {
  fixed_contract,
  object_major_access,
  field_major_access,
  field_major_vector_tiles,
  empty_profile_defaults_to_aos,
};

struct Shape {
  std::uint64_t rows = 0;
  std::uint64_t record_bytes = 0;
  std::uint64_t minimum_field_bytes = 0;
  std::uint32_t fields = 0;
  std::uint32_t hot_fields = 0;
};

struct AccessProfile {
  std::uint64_t object_major = 0;
  std::uint64_t field_major = 0;
};

struct Target {
  std::uint32_t vector_bytes = 0;
  std::uint32_t max_lanes = 1;
};

struct Decision {
  Kind kind = Kind::aos;
  std::uint32_t lanes = 1; // 1 for AoS and SoA
  Reason reason = Reason::empty_profile_defaults_to_aos;
  bool profile_used = false;
};

[[nodiscard]] inline bool valid_shape(const Shape& shape) noexcept {
  return shape.rows > 0 && shape.record_bytes > 0 &&
         shape.minimum_field_bytes > 0 &&
         shape.minimum_field_bytes <= std::numeric_limits<std::uint32_t>::max() &&
         shape.minimum_field_bytes <= shape.record_bytes &&
         shape.fields > 0 && shape.fields <= 1024 &&
         shape.minimum_field_bytes <= shape.record_bytes / shape.fields &&
         shape.hot_fields > 0 && shape.hot_fields <= shape.fields;
}

[[nodiscard]] inline bool valid_target(const Target& target) noexcept {
  return target.max_lanes > 0 && target.max_lanes <= 256;
}

[[nodiscard]] inline std::optional<Decision> advise(
    const Shape& shape,
    const AccessProfile& access,
    const Target& target,
    Contract contract = Contract::infer,
    std::uint32_t fixed_lanes = 0) noexcept {
  if (!valid_shape(shape) || !valid_target(target)) return std::nullopt;

  switch (contract) {
    case Contract::fixed_aos:
      if (fixed_lanes != 0) return std::nullopt;
      return Decision{Kind::aos, 1, Reason::fixed_contract, false};
    case Contract::fixed_soa:
      if (fixed_lanes != 0) return std::nullopt;
      return Decision{Kind::soa, 1, Reason::fixed_contract, false};
    case Contract::fixed_aosoa:
      if (fixed_lanes < 2 || fixed_lanes > target.max_lanes || !std::has_single_bit(fixed_lanes))
        return std::nullopt;
      return Decision{Kind::aosoa, fixed_lanes, Reason::fixed_contract, false};
    case Contract::infer:
      if (fixed_lanes != 0) return std::nullopt;
      break;
    default:
      return std::nullopt;
  }

  if (access.object_major == 0 && access.field_major == 0)
    return Decision{Kind::aos, 1, Reason::empty_profile_defaults_to_aos, false};

  if (access.object_major >= access.field_major)
    return Decision{Kind::aos, 1, Reason::object_major_access, true};

  // For a field-major workload, SoA is the conservative choice. Use AoSoA
  // only when multiple hot fields can share a target-supported vector tile.
  if (shape.hot_fields < 2 || target.vector_bytes < shape.minimum_field_bytes)
    return Decision{Kind::soa, 1, Reason::field_major_access, true};

  const std::uint32_t natural_lanes =
      target.vector_bytes / static_cast<std::uint32_t>(shape.minimum_field_bytes);
  const std::uint32_t lanes = std::bit_floor(std::min(natural_lanes, target.max_lanes));
  if (lanes < 2)
    return Decision{Kind::soa, 1, Reason::field_major_access, true};

  return Decision{Kind::aosoa, lanes, Reason::field_major_vector_tiles, true};
}

} // namespace atto::forge::layout_advisor
