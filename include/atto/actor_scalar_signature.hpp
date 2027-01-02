#pragma once
// Restricted lexer-backed metadata witness. Not a typed actor compiler,
// package authentication, body verification, effect proof or runtime authority.
#include "atto/scalar_lexer.hpp"
#include <algorithm>
#include <cstddef>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace atto::forge::actor_signature {
enum class Admission { metadata_only, signature_mismatch };
namespace detail {
using scalar::Kind;
enum class Type { integer, boolean, unit };
struct Param {
    Type type;
    bool mutable_binding;
    bool operator==(const Param&) const = default;
};
struct Signature {
    std::string name;
    std::vector<Param> params;
    Type result;
    bool operator==(const Signature&) const = default;
};
inline bool reserved(std::string_view name) {
    constexpr std::string_view words[] = {
        "actor","and","as","async","await","bool","borrow","break","case","catch","class",
        "const","continue","contract","copy","critical","declare","define","defer","dyn",
        "else","end","enum","false","fnc","for","guard","if","implements","import","in",
        "int","let","match","mtd","mut","namespace","null","or","pub","private","receive",
        "recover","return","routine","rt","select","self","share","state","struct","suspends",
        "take","then","trait","true","type","use","val","void","while","xor","panic","raise",
        "throw","trap","init","send","end_with_cleanup","tear_down","handle_state","on_panic",
        "on_throw","on_throws","on_raise","on_recover","on_start","on_stop","on_restart"
    };
    return std::find(std::begin(words),std::end(words),name)!=std::end(words);
}
inline bool ascii_identifier(std::string_view name) {
    auto letter=[](char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='_';};
    return !name.empty()&&letter(name.front())&&
        std::all_of(name.begin(),name.end(),[&](char c){return letter(c)||(c>='0'&&c<='9');});
}
class Cursor {
    std::string_view source_;
    scalar::Lexed lexed_;
    std::size_t at_=0;
    Kind kind() const { return lexed_.tokens.at(at_).kind; }
    std::string_view spelling() const {
        const auto& t=lexed_.tokens.at(at_);
        return source_.substr(t.offset,t.length);
    }
public:
    explicit Cursor(std::string_view source):source_(source),lexed_(scalar::tokenize(source)) {
        if (source.empty()||!lexed_.ok()) fail("lexical or source budget rejection");
    }
    [[noreturn]] void fail(const char* why) const {
        throw std::runtime_error(std::string("FORGE_ACTOR_SCALAR_HEADER: ")+why);
    }
    bool take(Kind k) {
        if(k!=Kind::end&&kind()==k){++at_;return true;}return false;
    }
    void expect(Kind k){if(!take(k))fail("unexpected header token");}
    bool take_word(std::string_view w) {
        if(kind()==Kind::name&&spelling()==w){++at_;return true;}return false;
    }
    void word(std::string_view w){if(!take_word(w))fail("unexpected header keyword");}
    std::string ident(){
        if(kind()!=Kind::name||!ascii_identifier(spelling())||reserved(spelling()))
            fail("expected non-reserved ASCII identity");
        std::string name(spelling());++at_;return name;
    }
    std::string namespace_name(){
        take_word("use");word("namespace");auto name=ident();expect(Kind::semicolon);return name;
    }
    void finish(){if(kind()!=Kind::end)fail("trailing declarations");}
    Type scalar_type(bool result){
        if(take_word("int"))return Type::integer;
        if(take_word("bool"))return Type::boolean;
        if(result&&take_word("void"))return Type::unit;
        fail("unsupported scalar type or ownership");
    }
    Signature signature(){
        auto name=ident();expect(Kind::lparen);
        std::vector<Param> params;std::set<std::string> names;
        if(!take(Kind::rparen)){
            do {
                if(params.size()>=32)fail("parameter budget");
                auto type=scalar_type(false);bool mut=take_word("mut");
                if(!names.insert(ident()).second)fail("duplicate parameter");
                params.push_back({type,mut});
                if(take(Kind::rparen))break;
                expect(Kind::comma);
            }while(true);
        }
        expect(Kind::colon);auto result=scalar_type(true);
        return {std::move(name),std::move(params),result};
    }
    void opaque_body(){
        expect(Kind::lbrace);std::size_t depth=1;
        while(depth){
            if(kind()==Kind::end)fail("unclosed body");
            if(kind()==Kind::lbrace&&++depth>128)fail("body nesting budget");
            if(kind()==Kind::rbrace)--depth;
            ++at_;
        }
    }
};
} // detail
inline Admission verify(std::string_view actor,std::string_view contract,std::string_view method){
    using detail::Cursor;using scalar::Kind;
    Cursor a(actor);auto ns=a.namespace_name();
    a.word("declare");a.word("pub");a.word("actor");auto owner=a.ident();
    a.word("implements");auto api=a.ident();a.expect(Kind::semicolon);a.finish();
    Cursor c(contract);
    if(c.namespace_name()!=ns)c.fail("contract namespace mismatch");
    c.word("define");c.word("pub");c.word("contract");
    if(c.ident()!=api)c.fail("contract identity mismatch");
    c.word("for");c.word("actor");c.word("as");c.word("mtd");
    auto required=c.signature();c.expect(Kind::semicolon);c.word("end");c.finish();
    Cursor m(method);
    if(m.namespace_name()!=ns)m.fail("method namespace mismatch");
    m.word("pub");m.word("mtd");m.expect(Kind::lparen);
    if(m.ident()!=owner)m.fail("actor identity mismatch");
    m.word("self");m.expect(Kind::rparen);
    auto actual=m.signature();m.opaque_body();m.finish();
    return required==actual?Admission::metadata_only:Admission::signature_mismatch;
}
} // namespace atto::forge::actor_signature
