#include "../include/atto/portable_unicode_identifier.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <string>
#include <string_view>
using namespace atto::forge::scalar;

static std::string encode(std::uint32_t cp) {
  std::string out;
  auto append=[&](std::uint32_t b){out.push_back(static_cast<char>(b));};
  if(cp<=0x7f) append(cp);
  else if(cp<=0x7ff) {append(0xc0|(cp>>6));append(0x80|(cp&63));}
  else if(cp<=0xffff) {append(0xe0|(cp>>12));append(0x80|((cp>>6)&63));append(0x80|(cp&63));}
  else {append(0xf0|(cp>>18));append(0x80|((cp>>12)&63));append(0x80|((cp>>6)&63));append(0x80|(cp&63));}
  return out;
}
int main() {
  static std::array<unsigned char,0x110000> oracle{};
  for(auto r:atto::unicode17::start_ranges) for(auto cp=r.lo;cp<=r.hi;++cp) oracle[cp]|=1;
  for(auto r:atto::unicode17::continue_ranges) for(auto cp=r.lo;cp<=r.hi;++cp) oracle[cp]|=2;
  std::uint64_t scalar_count=0,truncated=0,properties=0;
  for(std::uint32_t cp=0;cp<oracle.size();++cp) {
    assert(xid17_candidate_name_start(cp)==(cp=='_'||bool(oracle[cp]&1)));
    assert(xid17_candidate_name_part(cp)==bool(oracle[cp]&2)); properties+=2;
    auto bytes=encode(cp);
    if(cp>=0xd800&&cp<=0xdfff) {assert(unicode_at(bytes,0).width==0);continue;}
    const auto width=bytes.size();
    auto decoded=unicode_at(bytes,0);
    assert(decoded.value==cp&&decoded.width==width);
    std::string framed="x"+bytes+"y";
    decoded=unicode_at(framed,1);
    assert(decoded.value==cp&&decoded.width==width);
    for(std::size_t n=0;n<width;++n) {
      assert(unicode_at(std::string_view(bytes).substr(0,n),0).width==0);
      ++truncated;
    }
    assert(unicode_at(bytes,width).width==0);
    ++scalar_count;
  }
  std::uint64_t pairs=0;
  for(unsigned a=0;a<256;++a) for(unsigned b=0;b<256;++b) {
    const char bytes[]={static_cast<char>(a),static_cast<char>(b)};
    const auto d=unicode_at(std::string_view(bytes,2),0);
    if(a<128) assert(d.width==1&&d.value==a);
    else if(a>=194&&a<=223&&b>=128&&b<=191) assert(d.width==2&&d.value==((a&31)*64+(b&63)));
    else assert(d.width==0);
    ++pairs;
  }
  for(auto bytes:{"\xc0\x80","\xe0\x80\x80","\xed\xa0\x80","\xf0\x80\x80\x80","\xf4\x90\x80\x80","\xf5\x80\x80\x80","\xff"})
    assert(unicode_at(bytes,0).width==0);
  assert(!xid17_candidate_name_start(0x110000)&&!xid17_candidate_name_part(0xffffffff));
  assert(!portable_name_start(0x3042)&&xid17_candidate_name_start(0x3042));
  assert(portable_name_start(0x20bb7)&&xid17_candidate_name_start(0x20bb7));
  assert(!xid17_candidate_name_start(0x301)&&xid17_candidate_name_part(0x301));
  std::printf("FORGE_HOST_ONLY scalars=%llu truncations=%llu two_byte_inputs=%llu properties=%llu\n",
    static_cast<unsigned long long>(scalar_count),static_cast<unsigned long long>(truncated),
    static_cast<unsigned long long>(pairs),static_cast<unsigned long long>(properties));
}
