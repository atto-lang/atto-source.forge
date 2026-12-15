#pragma once
// Restricted private data-record projection from metadata, not source parsing.
#include "schema_inheritance_v1.hpp"

namespace atto::forge::schema_v1 {
inline std::string canonical_scalar_ir(const Declaration& declaration, const std::string& object_id) {
  if (!identifier(object_id) || declaration.base || declaration.sealed ||
      !declaration.contracts.empty() || !declaration.interfaces.empty())
    throw std::invalid_argument("unrepresented schema metadata");
  const auto effective=compose({declaration},{},{}).at(declaration.name);
  std::string result="{\"objects\":[{\"fields\":[";
  bool first=true;
  for (const auto& item : effective.fields) {
    const auto& f=item.field;
    if (f.range) throw std::invalid_argument("unrepresented refinement");
    const char* type=nullptr;
    switch(f.type) {
      case Scalar::boolean: type="bool"; break;
      case Scalar::i64: type="i64"; break;
      case Scalar::string: type="string"; break;
      case Scalar::bytes: type="bytes"; break;
      default: throw std::invalid_argument("invalid scalar");
    }
    if (!first) result+=",";
    first=false;
    // Names and IDs have already passed the bounded ASCII identifier check.
    result+="{\"id\":\""+item.id+"\",\"name\":\""+f.name+"\",\"nullable\":"+(f.nullable?"true":"false")+
        ",\"required\":"+(f.required?"true":"false")+",\"type\":\""+type+"\"}";
  }
  return result+"],\"id\":\""+object_id+"\",\"kind\":\"record\",\"name\":\""+declaration.name+"\"}],\"profile\":\"data\",\"schema\":\"atto.schema-ir.scalar.v1\"}";
}
} // namespace atto::forge::schema_v1
