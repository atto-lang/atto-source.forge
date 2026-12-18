#pragma once
// Restricted metadata entailment, not compiler or guest admission.
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <map>
#include <vector>

namespace atto::forge::schema_v1 {
enum class Scalar { boolean, i64, string, bytes };
struct Interval { std::int64_t min, max; };
struct Field {
  std::string name;
  Scalar type;
  bool required, nullable;
  std::optional<Interval> range;
};
enum class Status { proven, disproven, unknown };
struct Contract { std::string name; std::vector<Field> fields; };
inline bool identifier(std::string_view s) {
  if (s.empty() || s.size()>64 || s.front()<'a' || s.front()>'z') return false;
  for (char c : s) if (!(c>='a' && c<='z') && !(c>='0' && c<='9') && c!='_') return false;
  return true;
}
inline void validate(const Field& f) {
  if (!identifier(f.name)) throw std::invalid_argument("field name");
  switch(f.type) {
    case Scalar::boolean: case Scalar::i64: case Scalar::string: case Scalar::bytes: break;
    default: throw std::invalid_argument("scalar type");
  }
  if (f.range && (f.type!=Scalar::i64 || f.range->min>f.range->max))
    throw std::invalid_argument("field range");
}
inline bool entails(const Field& w, const Field& r) {
  validate(w); validate(r);
  if (w.name!=r.name || w.type!=r.type || (r.required && !w.required) || (!r.nullable && w.nullable)) return false;
  if (!r.range) return true;
  const auto b=w.range.value_or(Interval{std::numeric_limits<std::int64_t>::min(),std::numeric_limits<std::int64_t>::max()});
  return b.min>=r.range->min && b.max<=r.range->max;
}
inline std::map<std::string, Field> index(const std::vector<Field>& fs) {
  if (fs.size()>256) throw std::invalid_argument("field budget");
  std::map<std::string, Field> result;
  for (const auto& f: fs) {
    validate(f);
    if (!result.emplace(f.name,f).second) throw std::invalid_argument("duplicate field");
  }
  return result;
}
struct Report { bool admitted; std::map<std::string, Status> contracts; };
inline Report verify(const std::vector<Field>& writer, const std::vector<std::string>& required,
                     const std::vector<Contract>& catalog) {
  if (required.size()>128 || catalog.size()>128) throw std::invalid_argument("contract budget");
  const auto fields=index(writer);
  std::map<std::string,std::map<std::string, Field>> contracts;
  for (const auto& c: catalog) {
    if (!identifier(c.name) || !contracts.emplace(c.name,index(c.fields)).second)
      throw std::invalid_argument("contract name or duplicate");
  }
  Report report{true,{}};
  for (const auto& name: required) {
    if (!identifier(name) || report.contracts.contains(name)) throw std::invalid_argument("required contract");
    auto c=contracts.find(name);
    Status status=Status::unknown;
    if (c!=contracts.end()) {
      status=Status::proven;
      for (const auto& [key,r]: c->second) {
        auto w=fields.find(key);
        if (w==fields.end() ? r.required : !entails(w->second,r)) status=Status::disproven;
      }
    }
    report.contracts.emplace(name,status);
    report.admitted=report.admitted && status==Status::proven;
  }
  return report;
}
} // namespace atto::forge::schema_v1
