// Host-only reference for the checked i32 interval contract. Not guest lowering.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>
using I = std::int64_t;
constexpr I low = std::numeric_limits<std::int32_t>::min();
constexpr I high = std::numeric_limits<std::int32_t>::max();
struct Interval {
    I lo, hi;
    static Interval make(I a, I b) {
        if (a > b) return {1,0};
        if (a < low || b > high) std::abort();
        return {a,b};
    }
    bool empty() const { return lo > hi; }
    bool has(I x) const { return lo <= x && x <= hi; }
    bool operator==(const Interval&) const = default;
};
Interval meet(Interval a, Interval b) {
    if (a.empty() || b.empty()) return {1,0};
    return Interval::make(std::max(a.lo,b.lo),std::min(a.hi,b.hi));
}
Interval join(Interval a, Interval b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    return Interval::make(std::min(a.lo,b.lo),std::max(a.hi,b.hi));
}
enum class Op { lt, le, gt, ge, eq, ne };
constexpr std::array ops{Op::lt,Op::le,Op::gt,Op::ge,Op::eq,Op::ne};
bool predicate(Op op, I x, I k) {
    switch(op) { case Op::lt:return x<k; case Op::le:return x<=k; case Op::gt:return x>k; case Op::ge:return x>=k; case Op::eq:return x==k; case Op::ne:return x!=k; }
    std::abort();
}
Interval narrow(Interval d, Op op, std::int32_t k, bool truth) {
    if (d.empty()) return {1,0};
    if (!truth) {
        switch(op) { case Op::lt:op=Op::ge;break;case Op::le:op=Op::gt;break;case Op::gt:op=Op::le;break;case Op::ge:op=Op::lt;break;case Op::eq:op=Op::ne;break;case Op::ne:op=Op::eq;break; }
    }
    const I b=k;
    switch(op) {
        case Op::lt:d.hi=std::min(d.hi,b-1);break;
        case Op::le:d.hi=std::min(d.hi,b);break;
        case Op::gt:d.lo=std::max(d.lo,b+1);break;
        case Op::ge:d.lo=std::max(d.lo,b);break;
        case Op::eq:d.lo=std::max(d.lo,b);d.hi=std::min(d.hi,b);break;
        case Op::ne:if(d.lo==b)++d.lo;if(d.hi==b)--d.hi;break;
    }
    return Interval::make(d.lo,d.hi);
}
void require(bool b) { if(!b) std::abort(); }
int main() {
    constexpr std::array<I,13> v{low,low+1,-16,-8,-2,-1,0,1,2,8,16,high-1,high};
    std::vector<Interval> ds{{1,0}};
    for(I a:v) for(I b:v) if(a<=b) ds.push_back(Interval::make(a,b));
    std::uint64_t refinements=0, joins=0, compositions=0, hulls=0;
    for(auto d:ds) {
        require(join(d,{1,0})==d && join({1,0},d)==d);
        for(auto e:ds) for(I x:v) {
            require(meet(d,e).has(x)==(d.has(x)&&e.has(x)));
            require(!(d.has(x)||e.has(x))||join(d,e).has(x));
            ++joins;
        }
        for(auto op:ops) for(I k:v) for(bool truth:{false,true}) {
            auto r=narrow(d,op,static_cast<std::int32_t>(k),truth);
            // Independent endpoint oracle: only these points can bound the result.
            I first=high+1,last=low-1;
            for(I x:{d.lo,d.hi,k-1,k,k+1}) if(d.has(x)&&predicate(op,x,k)==truth) {
                first=std::min(first,x);last=std::max(last,x);
            }
            require(r==Interval::make(first,last));++hulls;
            for(I x:v) {
                require(!r.has(x)||d.has(x));
                require(!(d.has(x)&&predicate(op,x,k)==truth)||r.has(x));
                ++refinements;
                for(bool conjunction:{false,true}) {
                    auto s=conjunction==truth?narrow(r,Op::ge,0,truth):join(r,narrow(d,Op::ge,0,truth));
                    bool p=conjunction?(predicate(op,x,k)&&x>=0):(predicate(op,x,k)||x>=0);
                    require(!(d.has(x)&&p==truth)||s.has(x));++compositions;
                }
            }
        }
    }
    require(narrow({low,high},Op::lt,static_cast<std::int32_t>(low),true).empty());
    require(narrow({low,high},Op::gt,static_cast<std::int32_t>(high),true).empty());
    require(narrow(narrow({low,high},Op::lt,0,true),Op::ge,0,true).empty());
    require(narrow({0,0},Op::ne,0,true).empty());
    std::cout<<"I32_INTERVAL_DOMAIN_PASS refinements="<<refinements<<" joins="<<joins<<" compositions="<<compositions<<" exact_hulls="<<hulls<<'\n';
}
