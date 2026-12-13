#include "atto/grouped_array_layout.hpp"
#include <numeric>
#include "atto/parallel_partition.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>
using namespace atto::forge::array_layout;
static void require(bool ok) { if (!ok) throw std::runtime_error("parallel layout mismatch"); }
int main() {
    std::size_t cases=0, updates=0, padding=0;
    std::vector<std::uint32_t> order{0,1,2};
    do {
        for (unsigned cuts=0;cuts<4;++cuts) {
            std::vector<std::vector<std::uint32_t>> groups(1);
            for (unsigned i=0;i<order.size();++i) {
                groups.back().push_back(order[i]);
                if (i+1<order.size()&&(cuts&(1u<<i))) groups.emplace_back();
            }
            for (std::uint64_t n : {0,1,3,7,8,9,31,32,33,129}) {
                const auto plan=GroupedPlan::make({{8,8},{1,1},{8,8}},n,groups);require(plan.has_value());
                for (unsigned workers : {1u,2u,4u,7u}) {
                    std::vector<unsigned char> memory(plan->allocation_bytes(),0xA5), expected=memory, live(memory.size(),0);
                    std::vector<std::uint64_t> x(n),v(n),parts(workers,0);
                    std::vector<std::uint64_t> ox(n),ov(n),of(n);
                    for (std::uint64_t i=0;i<n;++i) {
                        ox[i]=plan->field_offset(0,i).value();of[i]=plan->field_offset(1,i).value();ov[i]=plan->field_offset(2,i).value();
                        x[i]=i*17+5;v[i]=i*3+1;
                        std::memcpy(memory.data()+ox[i],&x[i],8);std::memcpy(memory.data()+ov[i],&v[i],8);
                        memory[of[i]]=static_cast<unsigned char>(i%2);
                        for (auto o:{ox[i],ov[i]}) for (unsigned b=0;b<8;++b) {require(!live[o+b]);live[o+b]=1;}
                        require(!live[of[i]]);live[of[i]]=1;
                    }
                    expected=memory;
                    std::uint64_t sum=0;
                    for (std::uint64_t i=0;i<n;++i) {const auto value=x[i]+v[i]*3;std::memcpy(expected.data()+ox[i],&value,8);sum+=value;}
                    std::vector<std::thread> threads;
                    for (unsigned w=0;w<workers;++w) threads.emplace_back([&,w]{
                        const auto range=atto::parallel_partition::split(n,workers,w).value();
                        const auto begin=range.begin,end=range.end;
                        for (auto i=begin;i<end;++i) {
                            std::uint64_t a,b;std::memcpy(&a,memory.data()+ox[i],8);std::memcpy(&b,memory.data()+ov[i],8);
                            a+=b*3;std::memcpy(memory.data()+ox[i],&a,8);parts[w]+=a;
                        }
                    });
                    for (auto& t:threads)t.join();
                    std::uint64_t actual=0;for (auto v:parts)actual+=v;
                    require(actual==sum&&memory==expected);
                    for (std::size_t b=0;b<memory.size();++b)if(!live[b]){require(memory[b]==0xA5);++padding;}
                    ++cases;updates+=n;
                }
            }
        }
    } while (std::next_permutation(order.begin(),order.end()));
    require(cases==960&&updates==24288);
    std::cout<<"GROUPED_PARALLEL_PASS cases="<<cases<<" updates="<<updates<<" padding_bytes="<<padding<<'\n';
}
