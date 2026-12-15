#include "atto/physical_layout.hpp"
#include "atto/data_layout_advisor.hpp"
#include "atto/array_physical_layout.hpp"
#include <cassert>
#include <cstddef>
#include <cstdint>
using namespace atto::forge::layout;
struct Payload {std::int64_t count;std::int8_t flag;};
struct Packet {std::int8_t tag;Payload items[2];std::int16_t tail;};
int main(){
  {
  // Workload-aware advice is deterministic and never overrides a fixed
  // externally observable layout contract.
  namespace advisor = atto::forge::layout_advisor;
  using advisor::Shape; using advisor::Target; using advisor::AccessProfile;
  using advisor::Contract; using advisor::Reason; using advisor::advise;
  const Shape shape{100000, 32, 4, 8, 3};
  const Target avx2{32, 16};
  const auto object_major = advise(shape, AccessProfile{90, 10}, avx2);
  assert(object_major && object_major->kind == advisor::Kind::aos);
  assert(object_major->reason == Reason::object_major_access);
  assert(object_major->profile_used);
  const auto field_major = advise(shape, AccessProfile{5, 95}, avx2);
  assert(field_major && field_major->kind == advisor::Kind::aosoa);
  assert(field_major->lanes == 8);
  assert(field_major->reason == Reason::field_major_vector_tiles);
  const auto single_hot_column = advise(
      Shape{100000, 32, 4, 8, 1}, AccessProfile{1, 99}, avx2);
  assert(single_hot_column && single_hot_column->kind == advisor::Kind::soa);
  const auto no_vector = advise(shape, AccessProfile{1, 99}, Target{4, 1});
  assert(no_vector && no_vector->kind == advisor::Kind::soa);
  const auto no_profile = advise(shape, AccessProfile{}, avx2);
  assert(no_profile && no_profile->kind == advisor::Kind::aos);
  assert(!no_profile->profile_used);
  const auto fixed_abi = advise(
      shape, AccessProfile{1, 99}, avx2, Contract::fixed_aos);
  assert(fixed_abi && fixed_abi->kind == advisor::Kind::aos);
  assert(fixed_abi->reason == Reason::fixed_contract);
  assert(!fixed_abi->profile_used);
  const auto fixed_tile = advise(
      shape, AccessProfile{99, 1}, avx2, Contract::fixed_aosoa, 4);
  assert(fixed_tile && fixed_tile->kind == advisor::Kind::aosoa && fixed_tile->lanes == 4);
  // Explicit AoSoA(1) is a valid ABI layout even when no vectorization is possible.
  // Only inferred tiling requires at least two lanes.
  for (std::uint32_t cap = 1; cap <= 256; ++cap) {
    for (std::uint32_t lanes = 0; lanes <= 1025; ++lanes) {
      const auto fixed = advise(shape, AccessProfile{99, 1}, Target{0, cap},
                                Contract::fixed_aosoa, lanes);
      const bool expected = lanes != 0 && lanes <= cap &&
                            (lanes & (lanes - 1)) == 0;
      assert(bool(fixed) == expected);
      if (fixed) {
        assert(fixed->kind == advisor::Kind::aosoa && fixed->lanes == lanes);
        assert(fixed->reason == Reason::fixed_contract && !fixed->profile_used);
      }
    }
    const auto inferred = advise(shape, AccessProfile{1, 99}, Target{4, cap});
    assert(inferred && inferred->kind == advisor::Kind::soa && inferred->lanes == 1);
  }
  assert(!advise(shape, AccessProfile{}, avx2, Contract::fixed_soa, 4));
  assert(!advise(Shape{0, 32, 4, 8, 3}, AccessProfile{1, 1}, avx2));
  assert(!advise(Shape{100, 32, 4, 8, 9}, AccessProfile{1, 1}, avx2));
  assert(!advise(shape, AccessProfile{1, 1}, Target{32, 257}));

  assert(!advise(shape, AccessProfile{}, avx2, Contract::fixed_aosoa, 3));
  assert(!advise(shape, AccessProfile{}, avx2, static_cast<Contract>(99)));
  assert(!advise(Shape{100, 16, 4, 8, 3}, AccessProfile{1, 1}, avx2));
  const auto rounded = advise(shape, AccessProfile{1, 99}, Target{28, 7});
  assert(rounded && rounded->kind == advisor::Kind::aosoa && rounded->lanes == 4);
  }

  // Identical mixed-width five-row reference vectors used by Cranelift.
  const std::vector<atto::forge::array_layout::FieldSpec> shape{{1, 1}, {8, 8}, {2, 2}};
  const auto aos = atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::aos);
  assert(aos && aos->record_stride == 24 && aos->allocation_bytes == 120);
  assert(aos->field_offset(0, 0) == 0);
  assert(aos->field_offset(1, 0) == 8);
  assert(aos->field_offset(2, 0) == 16);
  assert(aos->field_offset(0, 4) == 96);
  assert(aos->field_offset(1, 4) == 104);
  assert(aos->field_offset(2, 4) == 112);

  const auto soa = atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::soa);
  assert(soa && !soa->record_stride && soa->allocation_bytes == 64);
  assert(soa->field_offset(0, 4) == 4);
  assert(soa->field_offset(1, 0) == 8);
  assert(soa->field_offset(1, 4) == 40);
  assert(soa->field_offset(2, 0) == 48);
  assert(soa->field_offset(2, 4) == 56);

  const auto aosoa = atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::aosoa, 4);
  assert(aosoa && !aosoa->record_stride && aosoa->tile_stride == 48);
  assert(aosoa->allocation_bytes == 96);
  assert(aosoa->field_offset(0, 0) == 0);
  assert(aosoa->field_offset(0, 3) == 3);
  assert(aosoa->field_offset(0, 4) == 48);
  assert(aosoa->field_offset(1, 0) == 8);
  assert(aosoa->field_offset(1, 3) == 32);
  assert(aosoa->field_offset(1, 4) == 56);
  assert(aosoa->field_offset(2, 0) == 40);
  assert(aosoa->field_offset(2, 3) == 46);
  assert(aosoa->field_offset(2, 4) == 88);
  assert(!aosoa->field_offset(0, 5));
  using ArrayKind = atto::forge::array_layout::Kind;
  assert(!atto::forge::array_layout::make_plan(shape, 5, static_cast<ArrayKind>(99)));
  auto corrupt_array_plan = *aosoa;
  corrupt_array_plan.kind = static_cast<ArrayKind>(99);
  assert(!corrupt_array_plan.field_offset(0, 0));
  corrupt_array_plan = *aosoa; corrupt_array_plan.tile_lanes = 3;
  assert(!corrupt_array_plan.field_offset(0, 0));
  corrupt_array_plan = *aosoa; corrupt_array_plan.fields[1].offset = 9;
  assert(!corrupt_array_plan.field_offset(1, 0));
  corrupt_array_plan = *aosoa; corrupt_array_plan.fields[1].tile_stride = 0;
  assert(!corrupt_array_plan.field_offset(1, 4));
  corrupt_array_plan = *aosoa; corrupt_array_plan.fields[1].element_stride = 0;
  assert(!corrupt_array_plan.field_offset(1, 1));
  corrupt_array_plan = *aosoa; corrupt_array_plan.fields[1].alignment = 0;
  assert(!corrupt_array_plan.field_offset(1, 0));
  corrupt_array_plan = *soa; corrupt_array_plan.tile_lanes = 2;
  assert(!corrupt_array_plan.field_offset(1, 0));
  for (const std::uint32_t lanes : {1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u, 256u, 512u, 1024u}) {
    const auto canonical = atto::forge::array_layout::make_plan(
        shape, 5, atto::forge::array_layout::Kind::aosoa, lanes);
    assert(canonical && canonical->tile_lanes == lanes);
  }
  assert(!atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::aosoa, 0));
  assert(!atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::aosoa, 3));
  assert(!atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::aosoa, 7));
  assert(!atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::aosoa, 257));
  assert(!atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::aosoa, 1025));
  assert(!atto::forge::array_layout::make_plan(shape, 5, atto::forge::array_layout::Kind::aos, 4));
  assert(!atto::forge::array_layout::make_plan({atto::forge::array_layout::FieldSpec{3, 2}}, 1, atto::forge::array_layout::Kind::soa));
  assert(!atto::forge::array_layout::make_plan(shape, UINT64_MAX, atto::forge::array_layout::Kind::aosoa, 4));

  const auto s=[](std::uint64_t n){return Type{Kind::scalar,{n,n},0,1};};
  const std::vector<Decl> declarations={
    {"Packet",{{"tag",s(1)},{"items",{Kind::nominal_array,{0,0},1,2}},{"tail",s(2)}}},
    {"Payload",{{"count",s(8)},{"flag",s(1)}}}
  };
  const auto p=plan(declarations);assert(p);
  assert(((*p)[0].storage==Storage{sizeof(Packet),alignof(Packet)}));
  assert(((*p)[1].storage==Storage{sizeof(Payload),alignof(Payload)}));
  assert(project(*p,0,{1,1,0})->first==offsetof(Packet,items)+sizeof(Payload)+offsetof(Payload,count));
  assert(project(*p,0,{1,1,1})->first==offsetof(Packet,items)+sizeof(Payload)+offsetof(Payload,flag));
  assert(project(*p,0,{2})->first==offsetof(Packet,tail));
  assert((project(*p,0,{1})->second==Storage{sizeof(Payload)*2,alignof(Payload)}));
  assert(!project(*p,0,{1,2,0}));assert(!project(*p,0,{1,1,2}));assert(!project(*p,0,{0,0}));
  auto bad=declarations;bad[0].fields[1].second.count=0;assert(!plan(bad));
  bad=declarations;bad[0].fields[1].second.owner=0;assert(!plan(bad));
  bad=declarations;bad[0].fields[1].second.owner=2;assert(!plan(bad));
  bad=declarations;bad[0].fields[1].second.count=UINT64_MAX;assert(!plan(bad));
  bad=declarations;bad[0].fields[1].second={Kind::scalar_array,{2,2},0,3};auto scalar=plan(bad);assert(scalar);
  assert(((*scalar)[0].storage==Storage{10,2}));assert(project(*scalar,0,{1,2})->first==6);
  assert(!project(*scalar,0,{1,3}));assert(!project(*scalar,0,{1,0,0}));
  bad=declarations;bad[0].fields[0].second={Kind::scalar,{3,2},0,1};assert(!plan(bad));
  bad=declarations;bad[0].fields[0].second={Kind::scalar,{1,1},0,2};assert(!plan(bad));
  bad=declarations;bad[0].fields[0].first="items";assert(!plan(bad));
  bad=declarations;bad[0].identity="Payload";assert(!plan(bad));
  assert(!plan(declarations,Limits{47,8,256,4096}));
  std::vector<Decl> deep;
  for(std::size_t i=0;i<256;++i)deep.push_back({std::to_string(i),{{"cell",i==255?s(8):Type{Kind::nominal,{0,0},i+1,1}}}});
  auto chain=plan(deep);assert(chain&&(*chain)[0].storage.size==8);
  deep.back().fields[0].second={Kind::nominal,{0,0},0,1};assert(!plan(deep));
}
