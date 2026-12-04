#pragma once
// Explicit hosted, closed literal-record AOT lane. No implicit capability,
// general scalar fallback, source-text emission, or guest heap allocation.
#include "atto/scalar_lexer.hpp"
#include "atto/decimal_i64.hpp"
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace atto::forge::hosted_stdio {
inline std::optional<std::string> compile(std::string_view source) {
  using scalar::Kind;
  const auto lex = scalar::tokenize(source);
  if (!lex.ok()) return std::nullopt;
  std::size_t at=0;
  auto peek=[&](){const auto& t=lex.tokens[at];return source.substr(t.offset,t.length);};
  auto eat=[&](Kind k,std::string_view text={}) {
    if (lex.tokens[at].kind!=k || (!text.empty() && peek()!=text)) return false;
    if(k!=Kind::end) ++at;
    return true;
  };
  auto word=[&](std::string_view s){return eat(Kind::name,s);};
  auto integer=[&]()->std::optional<i64>{
    const bool neg=eat(Kind::minus);
    if(lex.tokens[at].kind!=Kind::integer) return std::nullopt;
    const auto token=peek(); ++at;
    std::string digits=neg?"-":"";
    for(std::size_t i=0;i<token.size();++i){
      if(token[i]=='_'){
        if(i==0||i+1==token.size()||token[i-1]=='_'||token[i+1]=='_')return std::nullopt;
      }else digits+=token[i];
    }
    return parse_decimal_i64(digits);
  };
  auto value=[&]()->std::optional<std::string>{
    if(lex.tokens[at].kind==Kind::quoted){
      const auto token=peek();++at;std::string text;
      for(std::size_t i=1;i+1<token.size();++i){
        const char c=token[i];
        if(static_cast<unsigned char>(c)<32)return std::nullopt;
        if(c!='\\'){text+=c;continue;}
        if(++i+1>=token.size())return std::nullopt;
        switch(token[i]){
          case 'n':text+='\n';break;case 'r':text+='\r';break;case 't':text+='\t';break;
          case '\\':text+='\\';break;
          case 'u':{
            if(i+4>=token.size()-1)return std::nullopt;
            unsigned n=0;
            for(unsigned j=0;j<4;++j){
              const char h=token[++i];unsigned d;
              if(h>='0'&&h<='9')d=static_cast<unsigned>(h-'0');
              else if(h>='a'&&h<='f')d=static_cast<unsigned>(h-'a'+10);
              else if(h>='A'&&h<='F')d=static_cast<unsigned>(h-'A'+10);
              else return std::nullopt;
              n=n*16+d;
            }
            // Restricted escape profile: ASCII only; raw Unicode uses lexer validation.
            if(n>127)return std::nullopt;
            text+=static_cast<char>(n);break;
          }
          default:return std::nullopt;
        }
      }
      return text;
    }
    if(word("true"))return "true";
    if(word("false"))return "false";
    if(auto n=integer())return std::to_string(*n);
    return std::nullopt;
  };
  (void)word("pub");
  if(!word("fnc")||!word("main")||!eat(Kind::lparen)||!eat(Kind::rparen)||
     !eat(Kind::colon)||!word("int")||!eat(Kind::lbrace))return std::nullopt;
  std::vector<std::string> records;
  std::size_t total=0;
  while(word("stdio")){
    if(!eat(Kind::dot))return std::nullopt;
    bool spaced=false,newline=false;
    if(word("print")){}
    else if(word("println"))newline=true;
    else if(word("log"))spaced=newline=true;
    else return std::nullopt;
    if(!eat(Kind::lparen))return std::nullopt;
    std::string record;std::size_t count=0;
    if(!eat(Kind::rparen)){
      do{
        if(count==32)return std::nullopt;
        auto part=value();if(!part)return std::nullopt;
        if(count++ && spaced)record+=' ';
        record+=*part;
        if(record.size()>16384)return std::nullopt;
      }while(eat(Kind::comma));
      if(!eat(Kind::rparen))return std::nullopt;
    }
    if(!eat(Kind::semicolon))return std::nullopt;
    if(newline)record+='\n';
    if(record.size()>16384-total)return std::nullopt;
    total+=record.size();
    if(!record.empty())records.push_back(std::move(record));
  }
  if(!word("return"))return std::nullopt;
  const auto result=integer();
  if(!result||*result<0||*result>63||!eat(Kind::semicolon)||!eat(Kind::rbrace)||!eat(Kind::end))return std::nullopt;
  // Host must explicitly supply this symbol and synchronously copy/admit all bytes.
  // No direct stdout access; sink failure terminates instead of losing a record.
  std::string code="#include <cstddef>\nextern \"C\" int atto_host_stdout_record(const unsigned char*, std::size_t);\nint main(){\n";
  for(std::size_t i=0;i<records.size();++i){
    const auto name="record"+std::to_string(i);
    code+="static constexpr unsigned char "+name+"[]={";
    for(unsigned char c:records[i])code+=std::to_string(static_cast<unsigned>(c))+",";
    code+="};\nif(atto_host_stdout_record("+name+",sizeof "+name+")!=0)return 74;\n";
    if(code.size()>65536)return std::nullopt;
  }
  code+="return "+std::to_string(*result)+";\n}\n";
  if(code.size()>65536)return std::nullopt;
  return code;
}
}
