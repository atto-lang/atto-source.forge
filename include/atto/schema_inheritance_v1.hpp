#pragma once
// Restricted metadata composition, not mutable subtyping or guest admission.
#include "schema_scalar_contract_v1.hpp"
#include <set>
#include <algorithm>

namespace atto::forge::schema_v1 {
struct IdentifiedField { std::string id; Field field; };
struct Declaration {
  std::string name;
  std::optional<std::string> base;
  bool sealed;
  std::vector<IdentifiedField> fields;
  std::vector<std::string> contracts, interfaces;
};
enum class ObligationKind { contract, interface, trait };
struct Obligation { std::string name; ObligationKind kind; };
struct Effective {
  std::vector<std::string> ancestors;
  std::vector<IdentifiedField> fields;
  std::vector<std::string> contracts, unverified_interfaces;
  Report report;
  bool admitted;
};
inline std::vector<Field> plain_fields(const std::vector<IdentifiedField>& input) {
  std::vector<Field> result;
  for (const auto& item : input) result.push_back(item.field);
  return result;
}
inline std::map<std::string, Effective> compose(const std::vector<Declaration>& declarations,
    const std::vector<Obligation>& obligations, const std::vector<Contract>& catalog) {
  if (declarations.size()>128 || obligations.size()>256) throw std::invalid_argument("catalog budget");
  verify({}, {}, catalog);
  std::map<std::string, ObligationKind> kinds;
  for (const auto& o : obligations) {
    if (!identifier(o.name) || !kinds.emplace(o.name,o.kind).second ||
        (o.kind!=ObligationKind::contract && o.kind!=ObligationKind::interface && o.kind!=ObligationKind::trait))
      throw std::invalid_argument("invalid obligation");
  }
  std::map<std::string, const Declaration*> schemas;
  for (const auto& d : declarations) {
    if (!identifier(d.name) || kinds.contains(d.name) || !schemas.emplace(d.name,&d).second)
      throw std::invalid_argument("invalid declaration");
    if (d.fields.size()>256) throw std::invalid_argument("field budget");
    index(plain_fields(d.fields));
    std::set<std::string> ids;
    for (const auto& f : d.fields) if (!identifier(f.id) || !ids.insert(f.id).second)
      throw std::invalid_argument("invalid field identity");
    for (const auto* names : {&d.contracts,&d.interfaces}) {
      if (names->size()>128 || std::set<std::string>(names->begin(),names->end()).size()!=names->size())
        throw std::invalid_argument("invalid obligation list");
      for (const auto& n : *names) {
        auto k=kinds.find(n);
        if (k==kinds.end() || ((names==&d.contracts)!=(k->second==ObligationKind::contract)))
          throw std::invalid_argument("unknown or wrong kind obligation");
      }
    }
  }
  for (const auto& d : declarations) if (d.base && (!schemas.contains(*d.base) || schemas.at(*d.base)->sealed))
    throw std::invalid_argument("invalid base");
  std::map<std::string, Effective> out;
  while (out.size()<schemas.size()) {
    bool progress=false;
    for (const auto& [name,d] : schemas) {
      if (out.contains(name) || (d->base && !out.contains(*d->base))) continue;
      Effective e{{},{},{},{},{true,{}},true};
      std::map<std::string, IdentifiedField> fields;
      std::map<std::string,std::string> names;
      std::set<std::string> contracts(d->contracts.begin(),d->contracts.end()), interfaces(d->interfaces.begin(),d->interfaces.end());
      if (d->base) {
        const auto& parent=out.at(*d->base);
        e.ancestors=parent.ancestors; e.ancestors.insert(e.ancestors.begin(),*d->base);
        contracts.insert(parent.contracts.begin(),parent.contracts.end());
        interfaces.insert(parent.unverified_interfaces.begin(),parent.unverified_interfaces.end());
        e.admitted=parent.admitted;
        for (const auto& f : parent.fields) {fields.emplace(f.id,f); names.emplace(f.field.name,f.id);}
      }
      for (const auto& f : d->fields) {
        auto n=names.find(f.field.name); auto old=fields.find(f.id);
        if (n!=names.end() && n->second!=f.id) throw std::invalid_argument("inherited name collision");
        if (old!=fields.end() && !entails(f.field,old->second.field)) throw std::invalid_argument("inherited constraint or identity changed");
        fields.insert_or_assign(f.id,f); names.insert_or_assign(f.field.name,f.id);
      }
      if (fields.size()>256 || contracts.size()>128 || interfaces.size()>128) throw std::invalid_argument("effective budget");
      for (const auto& [id,f] : fields) { (void)id; e.fields.push_back(f); }
      e.contracts.assign(contracts.begin(),contracts.end());
      e.unverified_interfaces.assign(interfaces.begin(),interfaces.end());
      e.report=verify(plain_fields(e.fields),e.contracts,catalog);
      e.admitted=e.admitted && e.report.admitted && interfaces.empty();
      out.emplace(name,std::move(e)); progress=true;
    }
    if (!progress) throw std::invalid_argument("inheritance cycle");
  }
  return out;
}
} // namespace atto::forge::schema_v1
