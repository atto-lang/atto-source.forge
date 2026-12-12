#include "../compiler/ConstructorDelegationRank.hpp"
#include <cstdlib>
#include <iostream>
#include <vector>
using namespace oresforge::constructor_rank;
static void check(bool x) { if (!x) { std::cerr << "rank check failed\n"; std::abort(); } }
static std::size_t power(std::size_t base, std::size_t exp) {
    std::size_t result = 1; while (exp--) result *= base; return result;
}
int main() {
    std::size_t graphs=0, vectors=0, valid=0;
    for (std::size_t n=1;n<=5;++n) {
        for (std::size_t graph=0;graph<power(n+1,n);++graph) {
            ++graphs; auto code=graph; std::vector<Edge> edges(n);
            for(auto& e:edges) { auto digit=code%(n+1);code/=n+1;if(digit)e=digit-1; }
            // Independent terminal-elimination oracle.
            std::vector<int> expected(n,-1);
            for(std::size_t pass=0;pass<n;++pass)
                for(std::size_t i=0;i<n;++i)
                    if(expected[i]<0 && (!edges[i] || expected[*edges[i]]>=0))
                        expected[i]=edges[i]?expected[*edges[i]]+1:0;
            bool acyclic=true; for(auto r:expected) if(r<0) acyclic=false;
            Certificate out{};out.count=99;out.ranks.fill(255);
            check((certify(edges,out)==Error::none)==acyclic);
            if(acyclic) {
                check(out.count==n);
                for(std::size_t i=0;i<n;++i)check(out.ranks[i]==expected[i]);
            } else {
                check(out.count==99); for(auto r:out.ranks)check(r==255);
            }
            for(std::size_t encoded=0;encoded<power(n,n);++encoded) {
                ++vectors;auto digits=encoded;std::vector<std::uint8_t> ranks(n);
                bool correct=acyclic;
                for(std::size_t i=0;i<n;++i) {
                    ranks[i]=static_cast<std::uint8_t>(digits%n);digits/=n;
                    correct=correct && ranks[i]==expected[i];
                }
                check((validate(edges,ranks)==Error::none)==correct);
                if(correct)++valid;
            }
        }
    }
    check(graphs==8476 && vectors==24461766 && valid==1441);
    for(std::size_t n=1;n<=64;++n) {
        std::vector<Edge> chain(n);
        for(std::size_t i=1;i<n;++i)chain[i]=i-1;
        Certificate out{};check(certify(chain,out)==Error::none);
        check(out.ranks[n-1]==n-1);
        chain[0]=n-1;const auto old=out;
        check(certify(chain,out)==Error::cycle);
        check(out.count==old.count && out.ranks==old.ranks);
    }
    // Traverse a reverse-index chain before any suffix is cached, then a
    // long shared-tail family. Check the cycle failure publication boundary.
    {
        std::vector<Edge> reverse(64);
        for (std::size_t i=0;i<63;++i) reverse[i]=i+1;
        Certificate out{};
        check(certify(reverse,out)==Error::none);
        for(std::size_t i=0;i<64;++i) check(out.ranks[i]==63-i);
        for(std::size_t i=0;i<32;++i) reverse[i]=32;
        check(certify(reverse,out)==Error::none);
        for(std::size_t i=0;i<32;++i) check(out.ranks[i]==32);
        const auto previous=out;
        reverse[63]=32;
        check(certify(reverse,out)==Error::cycle);
        check(out.count==previous.count && out.ranks==previous.ranks);
    }
    Certificate out{}; out.count=77; out.ranks.fill(201);
    const auto unchanged=out;
    check(certify(std::vector<Edge>(65),out)==Error::size);
    check(out.count==unchanged.count && out.ranks==unchanged.ranks);
    check(certify(std::vector<Edge>{Edge{1}},out)==Error::edge);
    check(out.count==unchanged.count && out.ranks==unchanged.ranks);
    check(certify(std::vector<Edge>{},out)==Error::size);
    check(out.count==unchanged.count && out.ranks==unchanged.ranks);
    std::cout<<"FORGE_CONSTRUCTOR_RANK_PASS graphs="<<graphs<<" vectors="<<vectors<<" valid="<<valid<<" max_rank=63\n";
}
