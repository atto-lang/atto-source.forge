#pragma once
// Bounded native pair-projection reachability producer. The independent
// verifier is the final authority; invalid lifetimes never yield a certificate.
#include "closure_frame_pair_certificate.hpp"
#include <array>
#include <optional>
#include <utility>
#include <vector>
namespace atto::closure_frame {
struct Certificate {
    std::vector<std::vector<std::uint8_t>> masks;
    std::vector<std::span<const std::uint8_t>> views() const & {
        std::vector<std::span<const std::uint8_t>> out;
        for(const auto& m:masks)out.emplace_back(m);
        return out;
    }
    std::vector<std::span<const std::uint8_t>> views() const && = delete;
};
inline std::optional<Certificate> derive_certificate(std::size_t n,std::span<const Node> nodes) {
    const auto v=nodes.size();
    if(!n||n>32||!v||v>128)return std::nullopt;
    for(const auto& node:nodes){
        switch(node.op){
        case Op::begin:case Op::use:case Op::drop:if(node.cell>=n)return std::nullopt;break;
        case Op::nop:case Op::suspend:case Op::exit:if(node.cell!=0)return std::nullopt;break;
        default:return std::nullopt;
        }
        if(node.next.size()>v||(node.op==Op::exit?!node.next.empty():node.next.empty()))return std::nullopt;
        bool seen[128]{};
        for(auto j:node.next){if(j>=v||seen[j])return std::nullopt;seen[j]=true;}
    }
    Certificate cert;
    for(std::size_t i=0;i<n;++i)for(std::size_t j=i;j<n;++j){
        auto& mask=cert.masks.emplace_back(v,0);
        std::array<std::pair<std::size_t,unsigned>,512> queue{};
        std::size_t head=0,tail=1;queue[0]={0,0};mask[0]=1;
        while(head<tail){
            auto [u,m]=queue[head++];const auto& node=nodes[u];
            if(node.op==Op::suspend||node.op==Op::exit){if(m)return std::nullopt;}
            else if(node.op!=Op::nop){
                const unsigned bit=node.cell==i?1u:(i!=j&&node.cell==j?2u:0u);
                if(bit){
                    if(node.op==Op::begin){if(m&bit)return std::nullopt;m|=bit;}
                    else{if(!(m&bit))return std::nullopt;if(node.op==Op::drop)m^=bit;}
                }
            }
            for(auto dest:node.next)if(!(mask[dest]&(1u<<m))){
                if(tail==queue.size())return std::nullopt;
                mask[dest]|=static_cast<std::uint8_t>(1u<<m);queue[tail++]={dest,m};
            }
        }
    }
    std::vector<Cell> dummy;for(std::size_t i=0;i<n;++i)dummy.push_back({i,1,1});
    if(!verify({n,1,dummy,nodes},cert.views()))return std::nullopt;
    return cert;
}
} // namespace atto::closure_frame
