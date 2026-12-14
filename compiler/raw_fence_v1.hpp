#pragma once
#include <cstddef>
#include <string_view>

namespace oresforge::source_syntax {
enum class RawFenceStatus { not_opener, accepted, limit, unterminated };
struct RawFenceSpan {
  RawFenceStatus status;
  std::size_t begin=0, end=0, next=0;
};
// Context and UTF-8 source admission are caller obligations. Byte spans only.
inline RawFenceSpan scan_raw_fence(std::string_view s, std::size_t start) noexcept {
  if(start>=s.size() || s[start]!='|') return {RawFenceStatus::not_opener};
  auto q=start;
  while(q<s.size() && s[q]=='|') ++q;
  if(q==s.size() || (s[q]!='\'' && s[q]!='"' && s[q]!='`'))
    return {RawFenceStatus::not_opener};
  const auto width=q-start;
  if(width>32) return {RawFenceStatus::limit};
  for(auto at=q+1;at<s.size();) {
    if(s[at]!=s[q]) { ++at; continue; }
    auto next=at+1;
    while(next<s.size() && s[next]=='|') ++next;
    if(next-at-1==width) return {RawFenceStatus::accepted,q+1,at,next};
    at=next;
  }
  return {RawFenceStatus::unterminated};
}
} // namespace oresforge::source_syntax
