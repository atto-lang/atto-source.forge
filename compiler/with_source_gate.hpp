#pragma once
#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>

namespace oresforge::source_syntax {
// Look ahead only from an already recognized contextual word. The same
// ASCII trivia and depth limit are enforced by the production lexers.
inline bool with_update_brace_follows(std::string_view s, std::size_t p) {
  while (p<s.size()) {
    const char c=s[p];
    if(c==' ' || c=='\t' || c=='\n' || c=='\r' || c=='\v' || c=='\f') { ++p; continue; }
    if(s.substr(p,2)=="//") {
      p+=2;
      while(p<s.size() && s[p]!='\n' && s[p]!='\r') ++p;
      continue;
    }
    if(s.substr(p,2)=="/*") {
      const auto start=p;
      p+=2;
      std::size_t depth=1;
      while(depth) {
        if(p==s.size()) throw std::runtime_error("unterminated block comment at byte "+std::to_string(start));
        if(s.substr(p,2)=="/*") {
          if(++depth>128) throw std::runtime_error("block comment nesting too deep at byte "+std::to_string(start));
          p+=2;
        } else if(s.substr(p,2)=="*/") { --depth; p+=2; }
        else ++p;
      }
      continue;
    }
    return c=='{';
  }
  return false;
}
}
