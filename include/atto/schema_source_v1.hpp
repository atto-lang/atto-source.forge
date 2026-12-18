#pragma once
// Restricted source inspection only; not ordinary guest program admission.
#include "scalar_lexer.hpp"
#include "schema_scalar_ir_v1.hpp"

namespace atto::forge::schema_v1 {
struct Identity { std::string id, name; };
inline bool schema_source_name(std::string_view n) {
  static const std::set<std::string_view> reserved{"define","pub","schema","as","end","extends","implements","conforms","contract","class","struct","actor","interface","trait","optional","nullable","i64","bool","string","bytes"};
  return identifier(n) && !reserved.contains(n);
}
inline std::string inspect_schema_source(std::string_view source, const std::string& object_id,
    const std::string& object_name, const std::vector<Identity>& identities) {
  using scalar::Kind;
  auto fail=[](){throw std::invalid_argument("E_SCHEMA_BODY: invalid or unsupported source/identity");};
  if (source.empty() || source.size()>scalar::max_source_bytes || identities.size()>256 || !identifier(object_id)) fail();
  // Match the restricted ASCII preview: no comments, escapes or punctuation beyond separators.
  for (char c : source) if (!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c==','||c==';'||c==' '||c=='\t'||c=='\r'||c=='\n')) fail();
  const auto lexed=scalar::tokenize(source,2047);
  if (!lexed.ok() || lexed.tokens.size()>2048) fail();
  std::size_t i=0;
  auto kind=[&](Kind k){return i<lexed.tokens.size()&&lexed.tokens[i].kind==k;};
  auto word=[&](){if (!kind(Kind::name)) fail(); const auto& t=lexed.tokens.at(i);return source.substr(t.offset,t.length);};
  auto at=[&](std::string_view w){return kind(Kind::name)&&word()==w;};
  auto take=[&](std::string_view w){if(!at(w)) fail();++i;};
  take("define");take("schema");
  const std::string name(word()); ++i;
  if (!schema_source_name(name)||name!=object_name) fail();
  take("as");
  std::map<std::string,std::string> ids;
  std::set<std::string> used;
  for (const auto& entry:identities) if (!schema_source_name(entry.name)||!identifier(entry.id)||!ids.emplace(entry.name,entry.id).second||!used.insert(entry.id).second) fail();
  Declaration declaration{name,{},false,{},{},{}};
  while (!at("end")) {
    if (declaration.fields.size()>=256) fail();
    const bool optional=at("optional");if(optional)++i;
    const bool nullable=at("nullable");if(nullable)++i;
    const auto type=word();++i;
    Scalar s;
    if(type=="bool")s=Scalar::boolean;
    else if(type=="i64")s=Scalar::i64;
    else if(type=="string")s=Scalar::string;
    else if(type=="bytes")s=Scalar::bytes;
    else {fail();throw std::invalid_argument("unsupported type");}
    const std::string field(word());++i;
    if(!schema_source_name(field)||!kind(Kind::semicolon))fail();
    ++i;
    const auto id=ids.find(field);if(id==ids.end())fail();
    declaration.fields.push_back({id->second,{field,s,!optional,nullable,{}}});ids.erase(id);
  }
  take("end");
  if(!kind(Kind::end)||i+1!=lexed.tokens.size()||!ids.empty())fail();
  return canonical_scalar_ir(declaration,object_id);
}
} // namespace atto::forge::schema_v1
