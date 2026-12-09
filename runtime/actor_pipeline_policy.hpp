#pragma once
// Compatibility facade for the old host contract. Single canonical selector.
#include "runtime/actor_pipeline_selector.hpp"
namespace oresforge::runtime {
struct PipeStage { std::string id,type,role,inbound,outbound; };
using PipeEdge=PipelineEdge;
class ActorPipePolicy final {
  static std::vector<PipelineStage> convert(const std::vector<PipeStage>& stages) {
    if(stages.size()<2 || stages.size()>1024) throw std::invalid_argument("pipeline graph budget");
    std::vector<PipelineStage> result;
    result.reserve(stages.size());
    for(const auto& s:stages) {
      PipelineRole role;
      if(s.role=="readable") role=PipelineRole::readable;
      else if(s.role=="writable") role=PipelineRole::writable;
      else if(s.role=="transform") role=PipelineRole::transform;
      else if(s.role=="duplex") role=PipelineRole::duplex;
      else throw std::invalid_argument("invalid typed actor role");
      result.push_back({s.id,s.type,role,s.inbound,s.outbound});
    }
    return result;
  }
  ActorPipelineSelector selector_;
 public:
  ActorPipePolicy(const std::vector<PipeStage>& s,const std::vector<PipeEdge>& e):selector_(convert(s),e){}
  auto forward_all(const std::string& s){return selector_.forward_all(s);}
  auto forward(const std::string& s){return selector_.forward(s);}
  auto forward_round_robin(const std::string& s){return selector_.forward_round_robin(s);}
  auto forward_to(const std::string& s,const std::string& t){return selector_.forward_to(s,t);}
  auto forward_by_key(const std::string& s,std::string_view k){return selector_.forward_by_key(s,k);}
  void close(){selector_.retire();}
};
}
