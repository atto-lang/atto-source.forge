#include "compiler/raw_fence_v1.hpp"
#include <array>
#include <functional>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <string>
using namespace oresforge::source_syntax;
static void require(bool ok) { if(!ok) throw std::runtime_error("raw fence mismatch"); }
int main() {
  constexpr std::array<char,3> quotes={'\'', '"', '`'};
  // An array of characters, not a string_view literal: libc++ cannot take a
  // literal's length in a constant expression here.
  constexpr std::array<char,7> alphabet={'\'','"','`','|','\\','a','\n'};
  std::array<std::array<std::regex,3>,3> oracle;
  for(std::size_t q=0;q<quotes.size();++q) for(std::size_t w=1;w<=3;++w) {
    std::string pattern(1,quotes[q]);
    for(std::size_t i=0;i<w;++i) pattern+="\\|";
    oracle[q][w-1]=std::regex(pattern+"(?!\\|)");
  }
  std::size_t cases=0, accepted=0, rejected=0;
  std::function<void(std::string,unsigned)> visit=[&](std::string body,unsigned depth) {
    for(std::size_t q=0;q<quotes.size();++q) for(std::size_t w=1;w<=3;++w) {
      const auto prefix=std::string("é😀\r\n")+std::string(w,'|')+quotes[q];
      const auto start=prefix.size()-w-1;
      auto got=scan_raw_fence(prefix+body,start);
      std::smatch match;
      const bool found=std::regex_search(body,match,oracle[q][w-1]);
      require((got.status==RawFenceStatus::accepted)==found);
      if(found) {
        require(got.begin==prefix.size());
        require(got.end==prefix.size()+static_cast<std::size_t>(match.position()));
        require(got.next==got.end+1+w);
        ++accepted;
      } else { require(got.status==RawFenceStatus::unterminated); ++rejected; }
      ++cases;
    }
    if(depth) for(char c:alphabet) visit(body+c,depth-1);
  };
  visit("",5);
  require(cases==176472 && accepted==4539 && rejected==171933);
  std::size_t boundaries=0;
  for(char q:quotes) for(std::size_t w=1;w<=32;++w) {
    const auto p=std::string(w,'|');
    const auto body=std::string(1,q)+p+"|\r\né😀\\${x}";
    const auto s=p+q+body+q+p+" suffix";
    auto got=scan_raw_fence(s,0);
    require(got.status==RawFenceStatus::accepted && s.substr(got.begin,got.end-got.begin)==body);
    require(s.substr(got.next)==" suffix");
    require(scan_raw_fence(p+q+body,0).status==RawFenceStatus::unterminated);
    boundaries+=2;
  }
  require(scan_raw_fence(std::string(33,'|')+"'x'",0).status==RawFenceStatus::limit);
  require(scan_raw_fence("|>",0).status==RawFenceStatus::not_opener);
  require(scan_raw_fence("|x|",0).status==RawFenceStatus::not_opener);
  require(scan_raw_fence("",0).status==RawFenceStatus::not_opener);
  require(scan_raw_fence("x",2).status==RawFenceStatus::not_opener);
  boundaries+=5;
  std::cout<<"FORGE_RAW_FENCE_PASS cases="<<cases<<" accepted="<<accepted
           <<" rejected="<<rejected<<" boundaries="<<boundaries<<'\n';
}
