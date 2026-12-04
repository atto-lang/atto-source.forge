#pragma once
#include <cstdint>
#include <climits>
#include <stdexcept>
namespace oresforge::runtime::durable {
struct ProducerProgressV1 { std::uint64_t accepted=0,settled=0; };
enum class ProducerAdmissionV1 { Next, Duplicate, Expired, Gap, Committed };
// Pure bounded admission rule; storage must authenticate and verify the receipt
// before acting on Duplicate, and repeat the rule in its write transaction.
inline ProducerAdmissionV1 producer_admission_v1(ProducerProgressV1 p,std::uint64_t seq){
  if(p.accepted>INT64_MAX||p.settled>p.accepted||seq==0||seq>INT64_MAX)
    throw std::invalid_argument("INVALID_PRODUCER_PROGRESS");
  if(seq<=p.settled)return ProducerAdmissionV1::Expired;
  if(seq<=p.accepted)return ProducerAdmissionV1::Duplicate;
  if(p.accepted==INT64_MAX||seq!=p.accepted+1)return ProducerAdmissionV1::Gap;
  return ProducerAdmissionV1::Next;
}
inline bool producer_settlement_fits_v1(ProducerProgressV1 p,std::uint64_t expected,std::uint64_t through){
  return p.accepted<=INT64_MAX&&p.settled<=p.accepted&&expected<=through&&through<=p.accepted&&
    (through==p.settled||(expected==p.settled&&through>p.settled&&through-p.settled<=32));
}
} // namespace oresforge::runtime::durable
