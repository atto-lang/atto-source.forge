// Test-only observer of the production emitter's checked arithmetic.
// The generated body is unchanged except for two literal input nodes and
// the output boundary. Status 70 must leave the output and canaries intact.
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>
extern "C" int atto_test_probe(std::int64_t, std::int64_t, std::int64_t*);
using I=std::int64_t; using W=__int128_t;
int main(int argc,char** argv) {
  if(argc!=2)return 2;
  const std::string_view op(argv[1]);
  if(op!="add"&&op!="sub"&&op!="mul")return 2;
  // The native trap path writes its diagnostic on every rejected input.
  // Separate untouched guest controls assert the exact diagnostic.
  if(!std::freopen("/dev/null","w",stderr))return 3;
  constexpr I lo=std::numeric_limits<I>::min(),hi=std::numeric_limits<I>::max();
  unsigned count=0, traps=0;
  auto check=[&](I a,I b){
    const W x=a,y=b,want=op=="add"?x+y:op=="sub"?x-y:x*y;
    const bool overflow=want<lo||want>hi;
    std::array<I,3> out{0x1234,-731,0x5678};
    const int status=atto_test_probe(a,b,&out[1]);
    const I expected=overflow?-731:static_cast<I>(want);
    if(status!=(overflow?70:0)||out!=std::array<I,3>{0x1234,expected,0x5678}){
      std::printf("MISMATCH op=%s a=%lld b=%lld status=%d got=%lld\n",argv[1],(long long)a,(long long)b,status,(long long)out[1]);
      std::exit(1);
    }
    ++count;traps+=overflow;
  };
  for(I a=-128;a<=127;++a)for(I b=-128;b<=127;++b)check(a,b);
  const std::array<I,11> edges={lo,lo+1,-3037000500LL,-2,-1,0,1,2,3037000500LL,hi-1,hi};
  for(I a:edges)for(I b:edges)check(a,b);
  std::uint64_t state=0x8ef0d5721a67c931ULL;
  auto next=[&](){state^=state<<13;state^=state>>7;state^=state<<17;return std::bit_cast<I>(state);};
  for(int i=0;i<4096;++i){const I a=next(),b=next();check(a,b);}
  if(count!=69753||!traps)return 4;
  std::printf("FORGE_NATIVE_OPT_PASS op=%s comparisons=%u traps=%u\n",argv[1],count,traps);
}
