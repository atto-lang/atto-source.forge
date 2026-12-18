// Bounded host reference, not a Forge-compiled Atto guest or production runtime.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string_view>
using I=std::int64_t;
using Counts=std::array<I,2>;
using Used=std::array<Counts,6>;
struct Slot { int node=-1; I gen=0; bool operator==(const Slot&) const=default; };
struct Handle { unsigned owner; I gen; bool operator==(const Handle&) const=default; };
using Slots=std::array<Slot,2>;
using H=std::optional<Handle>;
constexpr I limit=std::numeric_limits<I>::max();
constexpr Used cap{{{3,3},{2,2},{3,3},{2,2},{2,3},{3,3}}};
constexpr std::array<Counts,2> q{{{2,1},{1,2}}};
constexpr std::array<int,3> nodes{0,3,5};
constexpr std::array<unsigned,6> paths{1,3,5,11,21,53};
static void require(bool ok){if(!ok)std::abort();}
static Used charges(const Slots& s){
    Used u{};
    for(unsigned n=0;n<6;++n)for(unsigned o=0;o<2;++o)
        if(s[o].node>=0&&(paths[static_cast<unsigned>(s[o].node)]&(1u<<n)))
            for(unsigned p=0;p<2;++p)u[n][p]+=q[o][p];
    return u;
}
static bool valid(const Slots& s,H h){return h&&s[h->owner].node>=0&&s[h->owner].gen==h->gen;}
static H replace(Slots& s,unsigned o,int n){
    if(s[o].gen==limit)return {};
    I g=s[o].gen+1;
    if(n>=0&&g==limit)return {};
    auto candidate=s;candidate[o]={n,g};auto used=charges(candidate);
    for(unsigned i=0;i<6;++i)for(unsigned p=0;p<2;++p)if(used[i][p]>cap[i][p])return {};
    s=candidate;return Handle{o,g};
}
static H reserve(Slots& s,unsigned o,int n){return s[o].node<0?replace(s,o,n):H{};}
static H transfer(Slots& s,H h,int n){return valid(s,h)&&s[h->owner].node!=n?replace(s,h->owner,n):H{};}
static bool retire(Slots& s,H h){return valid(s,h)&&replace(s,h->owner,-1).has_value();}
static void boundary(){
    Slots s{};s[0].gen=limit-1;auto before=s;require(!reserve(s,0,0)&&s==before);
    s[0].gen=limit-2;auto h=reserve(s,0,0);require(h&&h->gen==limit-1);before=s;
    require(!transfer(s,h,3)&&s==before);require(retire(s,h)&&s[0]==Slot{-1,limit});
    require(charges(s)==Used{});before=s;
    require(!retire(s,h)&&!transfer(s,h,3)&&!reserve(s,0,0)&&s==before);
    auto other=reserve(s,1,5);require(other&&retire(s,other)&&s[0]==before[0]&&charges(s)==Used{});
}
int main(int argc,char** argv){
    bool full=argc==2&&std::string_view(argv[1])=="--full-state";require(argc==1||full);boundary();
    unsigned accepted=0,denied=0,stale=0;
    constexpr unsigned radix=18,histories=radix*radix*radix*radix;
    for(unsigned h=0;h<histories;++h){
        Slots s{};std::array<H,2> live{},old{};unsigned code=h;std::printf("%u",h);
        for(unsigned step=0;step<4;++step){
            unsigned a=code%radix;code/=radix;unsigned o=a%2,op=a/2;bool ok=false;
            auto before=s;auto before_live=live;auto before_old=old;
            if(op<3&&!live[o]){live[o]=reserve(s,o,nodes[op]);ok=live[o].has_value();}
            else if(op>=3&&op<6&&live[o]){auto r=transfer(s,live[o],nodes[op-3]);if(r){old[o]=live[o];live[o]=r;ok=true;}}
            else if(op==6&&live[o]){require(retire(s,live[o]));old[o]=live[o];live[o].reset();ok=true;}
            else if(op==7&&old[o]){++stale;require(!retire(s,old[o]));}
            else if(op==8&&old[o]){++stale;require(!transfer(s,old[o],5));}
            if(ok)++accepted;else{++denied;require(s==before&&live==before_live&&old==before_old);}
            std::printf("\t%u",unsigned(ok));for(auto v:charges(s))std::printf(",%lld,%lld",(long long)v[0],(long long)v[1]);
            for(unsigned i=0;i<2;++i){
                require(live[i]?live[i]->owner==i&&valid(s,live[i]):s[i].node<0);
                require(!old[i]||(old[i]->owner==i&&!valid(s,old[i])));
                if(full)std::printf(",%d,%lld,%lld,%lld",s[i].node,(long long)s[i].gen,(long long)(live[i]?live[i]->gen:-1),(long long)(old[i]?old[i]->gen:-1));
            }
        }
        std::putchar('\n');for(auto r:live)if(r)require(retire(s,r));require(charges(s)==Used{});
    }
    require(accepted==133524&&denied==286380&&stale==2320);
    std::fprintf(stderr,"CBC_TREE_PARITY_PASS histories=%u operations=%u accepted=%u denied=%u stale=%u\n",histories,histories*4,accepted,denied,stale);
}
