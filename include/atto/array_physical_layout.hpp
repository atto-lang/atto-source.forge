#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace atto::forge::array_layout {

enum class Kind { aos, soa, aosoa };
enum class QuotaProfile { occupied, aligned_reservation };

[[nodiscard]] inline bool valid_kind(Kind kind) noexcept {
  return kind == Kind::aos || kind == Kind::soa || kind == Kind::aosoa;
}

struct FieldSpec {
  std::uint64_t bytes = 0;
  std::uint64_t alignment = 0;
};

struct FieldPlacement {
  std::uint64_t offset = 0;
  std::uint64_t element_stride = 0;
  std::uint64_t tile_stride = 0;
  std::uint64_t bytes = 0;
  std::uint64_t alignment = 0;
};

struct Plan {
  Kind kind = Kind::aos;
  std::uint64_t rows = 0;
  std::uint64_t allocation_bytes = 0;
  std::uint64_t allocation_alignment = 1;
  std::optional<std::uint64_t> record_stride;
  std::optional<std::uint64_t> tile_stride;
  std::vector<FieldPlacement> fields;

  [[nodiscard]] std::optional<std::uint64_t> field_offset(
      std::size_t field, std::uint64_t row) const noexcept {
    // Geometry only: mutable plan metadata is never an ownership permit.
    if (!valid_kind(kind) || field >= fields.size() || row >= rows) return std::nullopt;
    const auto& p = fields[field];
    if (p.bytes == 0 || p.bytes > 8 || p.alignment == 0 || p.alignment > 8 ||
        (p.alignment & (p.alignment - 1)) != 0 || p.bytes % p.alignment != 0 ||
        p.element_stride < p.bytes || p.element_stride % p.alignment != 0)
      return std::nullopt;
    if (kind != Kind::aosoa && tile_lanes != 1) return std::nullopt;
    std::optional<std::uint64_t> displacement;
    if (kind == Kind::aosoa) {
      if (!tile_stride || *tile_stride == 0) return std::nullopt;
      // The lane count is captured as the number of scalar elements in one
      // tile; it is stored separately below and validated by make_plan().
      if (tile_lanes == 0 || tile_lanes > 1024 ||
          (tile_lanes & (tile_lanes - 1)) != 0 ||
          p.tile_stride != *tile_stride || p.tile_stride % p.alignment != 0)
        return std::nullopt;
      const auto tile = row / tile_lanes;
      const auto lane = row % tile_lanes;
      const auto tile_bytes = checked_mul(tile, p.tile_stride);
      const auto lane_bytes = checked_mul(lane, p.element_stride);
      if (!tile_bytes || !lane_bytes) return std::nullopt;
      displacement = checked_add(*tile_bytes, *lane_bytes);
    } else {
      displacement = checked_mul(row, p.element_stride);
    }
    if (!displacement) return std::nullopt;
    const auto start = checked_add(p.offset, *displacement);
    if (!start || *start % p.alignment != 0) return std::nullopt;
    const auto end = checked_add(*start, p.bytes);
    if (!end || occupied_bytes > allocation_bytes || *end > occupied_bytes) return std::nullopt;
    return start;
  }

  std::uint32_t tile_lanes = 1;
  // End of the last physical segment, excluding allocator trailing padding.
  std::uint64_t occupied_bytes = 0;
  QuotaProfile quota_profile = QuotaProfile::aligned_reservation;
  std::uint64_t charged_bytes = 0;

 private:
  static std::optional<std::uint64_t> checked_add(
      std::uint64_t a, std::uint64_t b) noexcept {
    if (b > std::numeric_limits<std::uint64_t>::max() - a) return std::nullopt;
    return a + b;
  }

  static std::optional<std::uint64_t> checked_mul(
      std::uint64_t a, std::uint64_t b) noexcept {
    if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a)
      return std::nullopt;
    return a * b;
  }

  friend std::optional<Plan> make_plan(
      const std::vector<FieldSpec>&, std::uint64_t, Kind, std::uint32_t,
      std::uint64_t, std::uint64_t, QuotaProfile);
};

[[nodiscard]] inline bool power_of_two(std::uint64_t value) noexcept {
  return value != 0 && (value & (value - 1)) == 0;
}

// Shared physical-layout ABI: AoSoA lane counts are powers of two in 1..=1024.
[[nodiscard]] inline bool valid_aosoa_lanes(std::uint32_t lanes) noexcept {
  return lanes <= 1024 && power_of_two(lanes);
}

[[nodiscard]] inline std::optional<std::uint64_t> checked_add(
    std::uint64_t a, std::uint64_t b) noexcept {
  if (b > std::numeric_limits<std::uint64_t>::max() - a) return std::nullopt;
  return a + b;
}

[[nodiscard]] inline std::optional<std::uint64_t> checked_mul(
    std::uint64_t a, std::uint64_t b) noexcept {
  if (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a)
    return std::nullopt;
  return a * b;
}

[[nodiscard]] inline std::optional<std::uint64_t> align_up(
    std::uint64_t value, std::uint64_t alignment) noexcept {
  if (!power_of_two(alignment)) return std::nullopt;
  const auto rounded = checked_add(value, alignment - 1);
  if (!rounded) return std::nullopt;
  return *rounded & ~(alignment - 1);
}

// Produces a fixed layout for a future compiled allocation. The planner does
// not allocate, migrate live objects, or grant ownership/aliasing permission.
[[nodiscard]] inline std::optional<Plan> make_plan(
    const std::vector<FieldSpec>& fields, std::uint64_t rows, Kind kind,
    std::uint32_t lanes = 1,
    std::uint64_t max_bytes = static_cast<std::uint64_t>(
        std::numeric_limits<std::int64_t>::max()),
    std::uint64_t max_offset = static_cast<std::uint64_t>(
        std::numeric_limits<std::int64_t>::max()),
    QuotaProfile quota_profile = QuotaProfile::aligned_reservation) {
  if (quota_profile != QuotaProfile::occupied && quota_profile != QuotaProfile::aligned_reservation)
    return std::nullopt;
  if (!valid_kind(kind) || fields.empty() || fields.size() > 64 || max_bytes > max_offset)
    return std::nullopt;
  if (kind == Kind::aosoa && !valid_aosoa_lanes(lanes))
    return std::nullopt;
  if (kind != Kind::aosoa && lanes != 1) return std::nullopt;

  Plan plan;
  plan.kind = kind;
  plan.quota_profile = quota_profile;
  plan.rows = rows;
  plan.tile_lanes = lanes;
  for (const auto& field : fields) {
    if (field.bytes == 0 || field.bytes > 8 ||
        !power_of_two(field.alignment) || field.alignment > 8 ||
        field.bytes % field.alignment != 0)
      return std::nullopt;
    plan.allocation_alignment =
        std::max(plan.allocation_alignment, field.alignment);
  }
  plan.fields.reserve(fields.size());

  std::uint64_t cursor = 0;
  if (kind == Kind::aos) {
    for (const auto& field : fields) {
      const auto start = align_up(cursor, field.alignment);
      if (!start) return std::nullopt;
      plan.fields.push_back({*start, 0, 0, field.bytes, field.alignment});
      const auto end = checked_add(*start, field.bytes);
      if (!end) return std::nullopt;
      cursor = *end;
    }
    const auto stride = align_up(cursor, plan.allocation_alignment);
    if (!stride) return std::nullopt;
    plan.record_stride = *stride;
    for (auto& field : plan.fields) field.element_stride = *stride;
    const auto bytes = checked_mul(*stride, rows);
    if (!bytes) return std::nullopt;
    plan.allocation_bytes = *bytes;
    plan.occupied_bytes = *bytes;
  } else if (kind == Kind::soa) {
    for (const auto& field : fields) {
      const auto start = align_up(cursor, field.alignment);
      if (!start) return std::nullopt;
      plan.fields.push_back({*start, field.bytes, 0, field.bytes, field.alignment});
      const auto column = checked_mul(field.bytes, rows);
      if (!column) return std::nullopt;
      const auto end = checked_add(*start, *column);
      if (!end) return std::nullopt;
      cursor = *end;
    }
    const auto bytes = align_up(cursor, plan.allocation_alignment);
    if (!bytes) return std::nullopt;
    plan.allocation_bytes = *bytes;
    plan.occupied_bytes = cursor;
  } else {
    for (const auto& field : fields) {
      const auto start = align_up(cursor, field.alignment);
      if (!start) return std::nullopt;
      plan.fields.push_back({*start, field.bytes, 0, field.bytes, field.alignment});
      const auto column = checked_mul(field.bytes, lanes);
      if (!column) return std::nullopt;
      const auto end = checked_add(*start, *column);
      if (!end) return std::nullopt;
      cursor = *end;
    }
    const auto stride = align_up(cursor, plan.allocation_alignment);
    if (!stride) return std::nullopt;
    plan.tile_stride = *stride;
    for (auto& field : plan.fields) field.tile_stride = *stride;
    const auto rounded = checked_add(rows, lanes - 1);
    if (!rounded) return std::nullopt;
    const auto tile_count = *rounded / lanes;
    const auto bytes = checked_mul(*stride, tile_count);
    if (!bytes) return std::nullopt;
    plan.allocation_bytes = *bytes;
    plan.occupied_bytes = *bytes;
  }

  // The physical reservation must still fit max_offset, even when charging
  // occupied extent. This profile is accounting, not an allocator change.
  plan.charged_bytes = quota_profile == QuotaProfile::occupied
      ? plan.occupied_bytes : plan.allocation_bytes;
  if (plan.charged_bytes > max_bytes ||
      plan.allocation_bytes > max_offset)
    return std::nullopt;
  return plan;
}

} // namespace atto::forge::array_layout
