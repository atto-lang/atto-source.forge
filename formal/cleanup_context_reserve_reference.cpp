// HOST_REFERENCE_ONLY: serialized, fixed-slot pool accounting; no physical allocation.
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
struct Ticket { std::uint64_t pool; unsigned slot; std::uint64_t generation; };
class Pool {
    enum class Phase { free, pending, live };
    struct Slot { Phase phase{}; std::uint64_t generation{}, bytes{}; };
    std::array<Slot,2> slots{};
    const std::uint64_t capacity, identity;
    std::uint64_t used{};
    Slot* match(Ticket t,Phase phase) {
        if(t.pool!=identity||t.slot>=slots.size())return nullptr;
        auto& s=slots[t.slot];
        return s.phase==phase&&s.generation==t.generation?&s:nullptr;
    }
    bool release(Ticket t,Phase phase){
        auto* s=match(t,phase);if(!s)return false;
        used-=s->bytes;s->bytes=0;s->phase=Phase::free;return true;
    }
public:
    // Trusted caller supplies a unique, nonzero pool identity.
    explicit Pool(std::uint64_t cap,std::uint64_t id):capacity(cap),identity(id){assert(id!=0); }
    Pool(const Pool&)=delete;
    Pool& operator=(const Pool&)=delete;
    std::optional<Ticket> reserve(unsigned i,std::uint64_t ordinary,std::uint64_t emergency){
        if(i>=slots.size())return {};
        auto& s=slots[i];
        if(s.phase!=Phase::free||s.generation==UINT64_MAX||ordinary==0)return {};
        auto remaining=capacity-used;
        if(ordinary>remaining||emergency>remaining-ordinary)return {};
        s.bytes=ordinary+emergency;used+=s.bytes;s.phase=Phase::pending;++s.generation;
        return Ticket{identity,i,s.generation};
    }
    bool commit(Ticket t){auto* s=match(t,Phase::pending);if(!s)return false;s->phase=Phase::live;return true;}
    bool rollback(Ticket t){return release(t,Phase::pending);}
    // Trusted caller must establish physical quiescence before this call.
    bool retire(Ticket t){return release(t,Phase::live);}
    std::uint64_t charge()const{return used;}
};
int main(){
    unsigned histories=0,denials=0;
    for(unsigned cap=1;cap<=12;++cap)for(unsigned a=1;a<=6;++a)for(unsigned b=0;b<=6;++b)
    for(unsigned c=1;c<=6;++c)for(unsigned d=0;d<=6;++d){
        Pool p(cap,1);auto x=p.reserve(0,a,b);bool first=a+b<=cap;assert(bool(x)==first);
        if(!first){assert(p.charge()==0);++denials;continue;}
        auto y=p.reserve(1,c,d);bool second=a+b+c+d<=cap;assert(bool(y)==second);
        assert(p.charge()==a+b+(second?c+d:0));
        assert(p.commit(*x));assert(!p.rollback(*x));++denials;
        if(y){assert(p.rollback(*y));assert(!p.commit(*y));++denials;}else ++denials;
        assert(p.retire(*x));assert(!p.retire(*x));++denials;assert(p.charge()==0);
        auto z=p.reserve(0,1,0);assert(z&&z->generation!=x->generation);
        assert(!p.commit(*x));++denials;assert(p.rollback(*z));assert(p.charge()==0);++histories;
    }
    Pool p(UINT64_MAX,1);auto x=p.reserve(0,UINT64_MAX-1,1);assert(x&&p.commit(*x));
    assert(!p.reserve(1,1,0));assert(p.charge()==UINT64_MAX);assert(p.retire(*x));
    assert(!p.reserve(0,UINT64_MAX,1));assert(p.charge()==0);
    Pool left(4,1),right(4,2);auto a=left.reserve(0,1,1),b=right.reserve(0,1,1);
    assert(a&&b&&a->generation==b->generation);assert(!right.commit(*a));
    assert(right.commit(*b));assert(!right.retire(*a));assert(right.retire(*b));assert(left.rollback(*a));
    std::printf("histories=%u denials=%u uint64_boundary=pass foreign_ticket=pass\n",histories,denials);
}
