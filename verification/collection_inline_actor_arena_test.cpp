// Host-only differential over the existing fixed-slot actor arena.
// No raw Offset32 ABI, guest lowering, or actual stack-placement claim.
#include "runtime/actor_arena.hpp"
#include <vector>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

using oresforge::runtime::ActorArena;
static std::uint64_t checks=0;
static void check(bool ok) { ++checks; if(!ok) throw std::runtime_error("collection arena parity"); }
template<class F> static void denied(F f) {
    bool rejected=false;
    try { f(); } catch(const std::logic_error&) { rejected=true; }
    check(rejected);
}
template<std::size_t N> static std::array<std::byte,N*8> encode(const std::array<std::int64_t,N>& cells) {
    std::array<std::byte,N*8> out{};
    for(std::size_t i=0;i<N;++i){
        auto word=std::bit_cast<std::uint64_t>(cells[i]);
        for(unsigned b=0;b<8;++b) out[i*8+b]=static_cast<std::byte>((word>>(b*8))&255u);
    }
    return out;
}
template<std::size_t N> static std::array<std::int64_t,N> decode(const std::array<std::byte,N*8>& bytes) {
    std::array<std::int64_t,N> out{};
    for(std::size_t i=0;i<N;++i){
        std::uint64_t word=0;
        for(unsigned b=0;b<8;++b) word|=std::uint64_t{std::to_integer<unsigned>(bytes[i*8+b])}<<(b*8);
        out[i]=std::bit_cast<std::int64_t>(word);
    }
    return out;
}
template<std::size_t N> static std::uint64_t differential(ActorArena& arena, ActorArena::Turn turn) {
    const auto left=arena.allocate(turn,8), h=arena.allocate(turn,N*8), right=arena.allocate(turn,8);
    std::array<std::byte,8> left_expected{},right_expected{};
    left_expected.fill(std::byte{0xa5});right_expected.fill(std::byte{0x5a});
    arena.write(turn,left,left_expected);arena.write(turn,right,right_expected);
    std::array<std::int64_t,N> local{}, oracle{};
    for(std::size_t i=0;i<N;++i)local[i]=oracle[i]=static_cast<std::int64_t>(i)*17-32;
    arena.write(turn,h,encode(local));
    std::uint64_t cases=0;
    const auto step=[&](std::int64_t index){
        for(auto value:std::array<std::int64_t,5>{INT64_MIN,-1,0,42,INT64_MAX}){
            std::array<std::byte,N*8> before{},after{};
            arena.read(turn,h,before);
            auto actual=decode<N>(before);
            const bool admitted=index>=0&&static_cast<std::uint64_t>(index)<N;
            if(admitted){
                const auto k=static_cast<std::size_t>(index);
                local[k]=value;actual[k]=value;oracle[k]=value;
                arena.write(turn,h,encode(actual));
            }
            arena.read(turn,h,after);
            if(!admitted)check(after==before);
            check(decode<N>(after)==oracle);check(local==oracle);
            std::array<std::byte,8> guard{};
            arena.read(turn,left,guard);check(guard==left_expected);
            arena.read(turn,right,guard);check(guard==right_expected);
            ++cases;
        }
    };
    for(std::int64_t i=-20;i<=20;++i)step(i);
    for(auto i:std::array<std::int64_t,5>{INT64_MIN,-4294967296LL,2147483648LL,4294967296LL,INT64_MAX})step(i);
    arena.drop(turn,h);
    std::array<std::byte,N*8> output{};
    denied([&]{arena.read(turn,h,output);});
    const auto fresh=arena.allocate(turn,N*8);
    arena.read(turn,fresh,output);check(output==(std::array<std::byte,N*8>{}));
    denied([&]{arena.read(turn,h,output);});
    arena.drop(turn,fresh);arena.drop(turn,left);arena.drop(turn,right);
    return cases;
}
int main(){
    ActorArena arena(42,1);
    const auto turn=arena.begin_turn(42,1);
    const auto cases=differential<1>(arena,turn)+differential<2>(arena,turn)
        +differential<3>(arena,turn)+differential<8>(arena,turn)+differential<16>(arena,turn);
    check(cases==1150);
    std::vector<ActorArena::Handle> slots;
    while(slots.size()<ActorArena::Slots)slots.push_back(arena.allocate(turn,8));
    const std::array<std::byte,8> marker{std::byte{42}};
    arena.write(turn,slots.front(),marker);
    denied([&]{(void)arena.allocate(turn,8);});
    std::array<std::byte,8> out{};
    arena.read(turn,slots.front(),out);check(out==marker);
    for(auto h:slots)arena.drop(turn,h);
    arena.end_turn(turn);arena.retire();
    std::cout<<"FORGE_INLINE_ARENA_PASS cases="<<cases<<" checks="<<checks<<" guest_refinement=false\n";
}
