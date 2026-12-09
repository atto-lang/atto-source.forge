#pragma once
// Native reference planner. Requires a complete compiler-supplied CFG and
// independently checked pair-state certificate. No emitter or ownership claim.
#include "closure_frame_pair_certificate.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <vector>
namespace atto::closure_frame {
struct Geometry { std::uint64_t size, align; };
struct Placement { std::vector<Cell> cells; std::uint64_t used=0; };
inline std::optional<std::uint64_t> align_up(std::uint64_t x,std::uint64_t a) {
    if(!power(a))return std::nullopt;
    const auto rem=x%a, d=rem?a-rem:0;
    if(d>std::numeric_limits<std::uint64_t>::max()-x)return std::nullopt;
    return x+d;
}
inline std::optional<Placement> plan(std::uint64_t capacity,std::uint64_t base_alignment,
    std::span<const Geometry> geometry,std::span<const Node> nodes,Masks masks) {
    const auto n=geometry.size();
    if(!n||n>32||!power(base_alignment))return std::nullopt;
    std::vector<Cell> dummy;
    for(std::size_t i=0;i<n;++i) {
        const auto g=geometry[i];
        if(!g.size||g.size>capacity||!power(g.align)||g.align>base_alignment)return std::nullopt;
        dummy.push_back({i,1,1});
    }
    // Separate proof of lifetime validity from the physical placement.
    if(!verify({n,1,dummy,nodes},masks))return std::nullopt;
    bool conflict[32][32]{};
    std::size_t k=0;
    for(std::size_t i=0;i<n;++i)for(std::size_t j=i;j<n;++j) {
        if(i!=j)conflict[i][j]=conflict[j][i]=std::any_of(masks[k].begin(),masks[k].end(),[](auto x){return (x&8u)!=0;});
        ++k;
    }
    std::vector<std::size_t> order(n);for(std::size_t i=0;i<n;++i)order[i]=i;
    std::sort(order.begin(),order.end(),[&](auto i,auto j){
        const auto a=geometry[i],b=geometry[j];
        if(a.align!=b.align)return a.align>b.align;
        if(a.size!=b.size)return a.size>b.size;
        return i<j;
    });
    Placement out;out.cells.resize(n);
    bool placed[32]{};
    for(auto i:order) {
        std::array<std::uint64_t,33> candidates{};std::size_t count=1;
        for(std::size_t j=0;j<n;++j)if(placed[j]&&conflict[i][j])
            candidates[count++]=out.cells[j].offset+out.cells[j].size;
        std::optional<std::uint64_t> best;
        for(std::size_t k=0;k<count;++k) {
            auto off=align_up(candidates[k],geometry[i].align);
            if(!off||*off>capacity||geometry[i].size>capacity-*off)continue;
            const auto end=*off+geometry[i].size;
            bool ok=true;
            for(std::size_t j=0;j<n;++j)if(placed[j]&&conflict[i][j]) {
                const auto c=out.cells[j];
                if(*off<c.offset+c.size&&c.offset<end){ok=false;break;}
            }
            if(ok&&(!best||*off<*best))best=*off;
        }
        if(!best)return std::nullopt;
        out.cells[i]={*best,geometry[i].size,geometry[i].align};
        out.used=std::max(out.used,*best+geometry[i].size);placed[i]=true;
    }
    if(!verify({capacity,base_alignment,out.cells,nodes},masks))return std::nullopt;
    return out;
}
} // namespace atto::closure_frame
