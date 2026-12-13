#pragma once
#include "atto/array_physical_layout.hpp"
#include <utility>

namespace atto::forge::array_layout {
// Grouped SoAoS: ordered groups of compact AoS records. No ownership or
// guest admission authority. Distinguish occupied extent from reserved bytes.
class GroupedPlan final {
 public:
  struct Segment { std::uint64_t base, bytes, stride, alignment; };
  static std::optional<GroupedPlan> make(
      const std::vector<FieldSpec>& fields, std::uint64_t rows,
      const std::vector<std::vector<std::uint32_t>>& groups,
      std::uint64_t max_bytes = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()),
      std::uint64_t max_offset = std::numeric_limits<std::uint64_t>::max(),
      QuotaProfile profile = QuotaProfile::aligned_reservation) {
    if (profile != QuotaProfile::occupied && profile != QuotaProfile::aligned_reservation) return std::nullopt;
    if (max_bytes > max_offset) return std::nullopt;
    if (fields.empty() || fields.size() > 64 || groups.empty() || groups.size() > fields.size()) return std::nullopt;
    GroupedPlan p;
    p.rows_ = rows;
    p.profile_ = profile;
    p.locations_.resize(fields.size());
    std::vector<bool> seen(fields.size(), false);
    std::size_t accounted = 0;
    for (const auto& group : groups) {
      if (group.empty() || group.size() > fields.size() - accounted) return std::nullopt;
      std::vector<FieldSpec> local;
      for (const auto f : group) {
        if (f >= fields.size() || seen[f]) return std::nullopt;
        seen[f] = true;
        ++accounted;
        local.push_back(fields[f]);
      }
      auto record = make_plan(local, rows, Kind::aos, 1, max_bytes, max_offset);
      if (!record || !record->record_stride) return std::nullopt;
      const auto base = align_up(p.occupied_, record->allocation_alignment);
      if (!base) return std::nullopt;
      const auto end = checked_add(*base, record->allocation_bytes);
      if (!end || *end > max_bytes) return std::nullopt;
      for (std::size_t i = 0; i < group.size(); ++i) p.locations_[group[i]] = {p.records_.size(), i};
      p.segments_.push_back({*base, record->allocation_bytes, *record->record_stride, record->allocation_alignment});
      p.alignment_ = std::max(p.alignment_, record->allocation_alignment);
      p.occupied_ = *end;
      p.records_.push_back(std::move(*record));
    }
    if (std::find(seen.begin(), seen.end(), false) != seen.end()) return std::nullopt;
    const auto reserved = align_up(p.occupied_, p.alignment_);
    if (!reserved || *reserved > max_offset) return std::nullopt;
    p.charged_ = profile == QuotaProfile::occupied ? p.occupied_ : *reserved;
    if (p.charged_ > max_bytes) return std::nullopt;
    p.reserved_ = *reserved;
    return p;
  }
  [[nodiscard]] QuotaProfile quota_profile() const noexcept { return profile_; }
  [[nodiscard]] std::uint64_t charged_bytes() const noexcept { return charged_; }
  [[nodiscard]] std::uint64_t occupied_bytes() const noexcept { return occupied_; }
  [[nodiscard]] std::uint64_t allocation_bytes() const noexcept { return reserved_; }
  [[nodiscard]] std::uint64_t allocation_alignment() const noexcept { return alignment_; }
  [[nodiscard]] const std::vector<Segment>& segments() const noexcept { return segments_; }
  [[nodiscard]] std::optional<std::uint64_t> field_offset(std::size_t field, std::uint64_t row) const noexcept {
    if (field >= locations_.size() || row >= rows_) return std::nullopt;
    const auto& loc = locations_[field];
    if (loc.segment >= records_.size() || loc.segment >= segments_.size()) return std::nullopt;
    const auto relative = records_[loc.segment].field_offset(loc.field, row);
    if (!relative) return std::nullopt;
    return checked_add(segments_[loc.segment].base, *relative);
  }
 private:
  GroupedPlan() = default;
  struct Location { std::size_t segment = 0, field = 0; };
  std::uint64_t rows_ = 0, occupied_ = 0, reserved_ = 0, alignment_ = 1;
  QuotaProfile profile_ = QuotaProfile::aligned_reservation;
  std::uint64_t charged_ = 0;
  std::vector<Location> locations_;
  std::vector<Segment> segments_;
  std::vector<Plan> records_;
};
} // namespace atto::forge::array_layout
