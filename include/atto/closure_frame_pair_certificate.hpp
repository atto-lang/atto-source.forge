#pragma once
// Portable native candidate for the shared pair-projection frame contract.
// No allocation or code generation is performed here. Callers must supply
// complete trusted CFGs and independently establish physical base alignment.
#include <cstddef>
#include <cstdint>
#include <span>
namespace atto::closure_frame {
enum class Op : std::uint8_t { begin, use, drop, nop, suspend, exit };
struct Cell { std::uint64_t offset, size, align; };
struct Node { Op op; std::uint32_t cell; std::span<const std::uint32_t> next; };
struct Problem {
    std::uint64_t capacity, base_alignment;
    std::span<const Cell> cells;
    std::span<const Node> nodes;
};
using Masks = std::span<const std::span<const std::uint8_t>>;
constexpr bool power(std::uint64_t x) noexcept { return x && !(x & (x - 1)); }
inline bool verify(const Problem& p, Masks masks) noexcept {
    const auto n=p.cells.size(), v=p.nodes.size();
    if (!n || n>32 || !v || v>128 || !power(p.base_alignment) ||
        masks.size()!=n*(n+1)/2) return false;
    for (const auto& c:p.cells)
        if (!c.size || !power(c.align) || c.align>p.base_alignment ||
            c.offset%c.align || c.offset>p.capacity || c.size>p.capacity-c.offset) return false;
    for (const auto& node:p.nodes) {
        switch(node.op) {
        case Op::begin: case Op::use: case Op::drop:
            if(node.cell>=n) return false;
            break;
        case Op::nop: case Op::suspend: case Op::exit:
            if(node.cell!=0) return false; // canonical absent cell
            break;
        default: return false;
        }
        if(node.next.size()>v || (node.op==Op::exit ? !node.next.empty() : node.next.empty())) return false;
        bool seen[128]{};
        for(auto j:node.next) {
            if(j>=v || seen[j]) return false;
            seen[j]=true;
        }
    }
    std::size_t k=0;
    for(std::size_t i=0;i<n;++i) for(std::size_t j=i;j<n;++j) {
        // Order: singleton i, then (i,i+1)...(i,n-1).
        const unsigned count=i==j?2:4, limit=(1u<<count)-1;
        const bool overlap=i!=j && p.cells[i].offset<p.cells[j].offset+p.cells[j].size &&
            p.cells[j].offset<p.cells[i].offset+p.cells[i].size;
        auto states=masks[k++];
        if(states.size()!=v || !(states[0]&1u)) return false;
        for(auto m:states) if(m>limit) return false;
        for(std::size_t u=0;u<v;++u) for(unsigned m=0;m<count;++m) {
            if(!(states[u]&(1u<<m))) continue;
            if(overlap && m==3) return false;
            const auto& node=p.nodes[u];
            unsigned out=m;
            if(node.op==Op::exit || node.op==Op::suspend) {
                if(m) return false;
            } else if(node.op!=Op::nop) {
                const unsigned bit=node.cell==i?1u:(i!=j && node.cell==j?2u:0u);
                if(bit) {
                    if(node.op==Op::begin) {
                        if(m&bit) return false;
                        out=m|bit;
                    } else {
                        if(!(m&bit)) return false;
                        if(node.op==Op::drop) out=m^bit;
                    }
                }
            }
            if(overlap && out==3) return false;
            for(auto dest:node.next) if(!(states[dest]&(1u<<out))) return false;
        }
    }
    return true;
}
} // namespace atto::closure_frame
