#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

namespace atto::ai {
constexpr std::size_t max_fields=32, max_string=1024, max_input=16384;
enum class Kind : std::uint8_t { integer, boolean, string };
enum class Status : std::uint8_t { ok, schema, syntax, field, type, range, unicode, budget, stale, terminal };
struct Field { std::string_view name; Kind kind; };
struct Value {
    Kind kind{};
    std::int64_t integer{};
    bool boolean{};
    std::array<char,max_string> string{};
    std::size_t length{};
};
struct Record { std::array<Value,max_fields> values{}; std::size_t count{}; bool repaired{}; };
constexpr bool digit(char c) { return c>='0'&&c<='9'; }
constexpr bool alpha(char c) { return c>='a'&&c<='z'; }
class Plan {
    std::array<std::array<char,64>,max_fields> names_{};
    std::array<std::size_t,max_fields> lengths_{};
    std::array<Kind,max_fields> kinds_{};
    std::size_t count_{};
public:
    explicit Plan(const Field* fields,std::size_t count) {
        if(!fields||!count||count>max_fields)return;
        for(std::size_t i=0;i<count;++i){
            const auto f=fields[i];
            if(f.name.empty()||f.name.size()>64||!alpha(f.name.front()))return;
            if(f.kind!=Kind::integer&&f.kind!=Kind::boolean&&f.kind!=Kind::string)return;
            for(char c:f.name)if(!alpha(c)&&!digit(c)&&c!='_')return;
            for(std::size_t j=0;j<i;++j)if(name(j)==f.name)return;
            for(std::size_t j=0;j<f.name.size();++j)names_[i][j]=f.name[j];
            lengths_[i]=f.name.size();kinds_[i]=f.kind;
        }
        count_=count;
    }
    std::size_t count() const{return count_;}
    std::string_view name(std::size_t i) const{return i<max_fields?std::string_view(names_[i].data(),lengths_[i]):std::string_view{};}
    Kind kind(std::size_t i) const{return i<max_fields?kinds_[i]:Kind::integer;}
};
namespace detail {
struct Parser {
    std::string_view input;
    std::size_t pos{};
    Status error{Status::ok};
    bool fail(Status s){error=s;return false;}
    char peek() const{return pos<input.size()?input[pos]:'\0';}
    void ws(){while(pos<input.size()&&(peek()==' '||peek()=='\t'||peek()=='\r'||peek()=='\n'))++pos;}
    bool take(char c){ws();if(pos==input.size()||peek()!=c)return false;++pos;return true;}
    bool emit(std::uint32_t cp,Value& v){
        if(cp>0x10ffffu||(cp>=0xd800u&&cp<=0xdfffu))return fail(Status::unicode);
        const unsigned n=cp<0x80u?1u:cp<0x800u?2u:cp<0x10000u?3u:4u;
        if(n>v.string.size()-v.length)return fail(Status::budget);
        auto put=[&](std::uint32_t b){v.string[v.length++]=static_cast<char>(b);};
        if(n==1){put(cp);return true;}
        put((n==2?0xc0u:n==3?0xe0u:0xf0u)|(cp>>(6u*(n-1u))));
        for(unsigned i=n-1;i>0;--i)put(0x80u|((cp>>(6u*(i-1u)))&0x3fu));
        return true;
    }
    bool hex4(std::uint32_t& x){
        x=0;
        for(unsigned i=0;i<4;++i){
            if(pos==input.size())return fail(Status::syntax);
            const char c=input[pos++];unsigned d;
            if(digit(c))d=static_cast<unsigned>(c-'0');
            else if(c>='a'&&c<='f')d=static_cast<unsigned>(c-'a')+10u;
            else if(c>='A'&&c<='F')d=static_cast<unsigned>(c-'A')+10u;
            else return fail(Status::syntax);
            x=(x<<4u)|d;
        }
        return true;
    }
    bool string(Value& v){
        if(!take('"'))return fail(Status::type);
        while(pos<input.size()){
            const unsigned c=static_cast<unsigned char>(input[pos++]);
            if(c=='"')return true;
            if(c<0x20u)return fail(Status::syntax);
            std::uint32_t cp=c;
            if(c=='\\'){
                if(pos==input.size())return fail(Status::syntax);
                switch(input[pos++]){
                case '"':cp='"';break;case '\\':cp='\\';break;case '/':cp='/';break;
                case 'b':cp=8;break;case 'f':cp=12;break;case 'n':cp=10;break;
                case 'r':cp=13;break;case 't':cp=9;break;
                case 'u':
                    if(!hex4(cp))return false;
                    if(cp>=0xd800u&&cp<=0xdbffu){
                        if(input.size()-pos<2||input[pos]!='\\'||input[pos+1]!='u')return fail(Status::unicode);
                        pos+=2;std::uint32_t lo;
                        if(!hex4(lo))return false;
                        if(lo<0xdc00u||lo>0xdfffu)return fail(Status::unicode);
                        cp=0x10000u+((cp-0xd800u)<<10u)+(lo-0xdc00u);
                    }
                    break;
                default:return fail(Status::syntax);
                }
            }else if(c>=0x80u){
                const unsigned n=c>=0xc2u&&c<=0xdfu?2u:c>=0xe0u&&c<=0xefu?3u:c>=0xf0u&&c<=0xf4u?4u:0u;
                if(!n||input.size()-pos<n-1u)return fail(Status::unicode);
                cp=c&(n==2?0x1fu:n==3?0x0fu:0x07u);
                for(unsigned j=1;j<n;++j){
                    const unsigned b=static_cast<unsigned char>(input[pos++]);
                    if((b&0xc0u)!=0x80u)return fail(Status::unicode);
                    cp=(cp<<6u)|(b&0x3fu);
                }
                if(cp<(n==2?0x80u:n==3?0x800u:0x10000u))return fail(Status::unicode);
            }
            if(!emit(cp,v))return false;
        }
        return fail(Status::syntax);
    }
    bool integer(Value& v){
        ws();const bool neg=peek()=='-';if(neg)++pos;
        if(!digit(peek()))return fail(Status::type);
        const auto begin=pos;std::uint64_t n=0;
        const std::uint64_t bound=static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())+(neg?1u:0u);
        while(digit(peek())){
            const auto d=static_cast<unsigned>(peek()-'0');
            if(n>(bound-d)/10u)return fail(Status::range);
            n=n*10u+d;++pos;
        }
        if(pos-begin>1&&input[begin]=='0')return fail(Status::syntax);
        v.integer=neg?(n==bound?std::numeric_limits<std::int64_t>::min():-static_cast<std::int64_t>(n)):static_cast<std::int64_t>(n);
        return true;
    }
    bool boolean(Value& v){
        ws();
        if(input.substr(pos,4)=="true"){v.boolean=true;pos+=4;return true;}
        if(input.substr(pos,5)=="false"){v.boolean=false;pos+=5;return true;}
        return fail(Status::type);
    }
};
}
// Trusted native ownership boundary: valid nonaliasing input/output and one carrier.
// No recursion or dynamic allocation; failure leaves output unchanged.
inline Status decode(std::string_view input,const Plan& plan,bool recover,Record& output){
    if(input.size()>max_input)return Status::budget;
    const auto count=plan.count();if(!count)return Status::schema;
    detail::Parser p{input};Record staged{};staged.count=count;
    std::uint32_t seen=0;
    if(!p.take('{'))return Status::syntax;
    for(;;){
        Value key{};if(!p.string(key))return p.error;
        std::size_t i=0;
        for(;i<count;++i)if(plan.name(i)==std::string_view(key.string.data(),key.length))break;
        if(i==count||i>=max_fields)return Status::field;
        const auto mask=std::uint32_t{1}<<i;if(seen&mask)return Status::field;
        if(!p.take(':'))return Status::syntax;
        auto& value=staged.values[i];value.kind=plan.kind(i);
        bool parsed=false;
        switch(value.kind){
        case Kind::integer:parsed=p.integer(value);break;
        case Kind::boolean:parsed=p.boolean(value);break;
        case Kind::string:parsed=p.string(value);break;
        }
        if(!parsed)return p.error;
        seen|=mask;
        if(p.take('}'))break;
        if(!p.take(','))return Status::syntax;
        if(recover&&p.take('}')){staged.repaired=true;break;}
    }
    p.ws();if(p.pos!=input.size())return Status::syntax;
    const auto expected=count==32?UINT32_MAX:((std::uint32_t{1}<<count)-1u);
    if(seen!=expected)return Status::field;
    output=staged;return Status::ok;
}
enum class Phase : std::uint8_t { open, committed, cancelled, timed_out, failed };
class Request {
    const Plan plan_;
    const bool recover_;
    std::array<char,max_input> buffer_{};
    std::size_t size_{},used_{},chunks_{},byte_limit_,chunk_limit_;
    std::uint64_t epoch_{1},deadline_;
    unsigned attempts_{1},attempt_limit_;
    Phase phase_{Phase::open};
    void clear(){for(std::size_t i=0;i<size_;++i)buffer_[i]=0;size_=0;}
    void terminate(Phase phase){clear();phase_=phase;}
    Status admit(std::uint64_t epoch,std::uint64_t now){
        if(epoch!=epoch_)return Status::stale;
        if(phase_!=Phase::open)return Status::terminal;
        if(now>=deadline_){terminate(Phase::timed_out);return Status::terminal;}
        return Status::ok;
    }
public:
    Request(const Plan& plan,bool recover,std::size_t bytes,std::size_t chunks,unsigned attempts,std::uint64_t deadline)
      :plan_(plan),recover_(recover),byte_limit_(bytes),chunk_limit_(chunks),deadline_(deadline),attempt_limit_(attempts){
        if(!plan.count()||!bytes||bytes>max_input||!chunks||chunks>128||!attempts||attempts>8||!deadline)phase_=Phase::failed;
    }
    Request(const Request&)=delete;Request& operator=(const Request&)=delete;
    ~Request(){clear();}
    Phase phase()const{return phase_;}
    std::uint64_t epoch()const{return epoch_;}
    std::size_t used()const{return used_;}
    Status append(std::uint64_t epoch,std::uint64_t now,std::string_view bytes){
        const auto s=admit(epoch,now);if(s!=Status::ok)return s;
        if(bytes.empty()||chunks_==chunk_limit_||bytes.size()>byte_limit_-used_){terminate(Phase::failed);return Status::budget;}
        for(char c:bytes)buffer_[size_++]=c;
        ++chunks_;used_+=bytes.size();return Status::ok;
    }
    Status retry(std::uint64_t epoch,std::uint64_t now){
        const auto s=admit(epoch,now);if(s!=Status::ok)return s;
        if(attempts_==attempt_limit_||used_==byte_limit_||chunks_==chunk_limit_){terminate(Phase::failed);return Status::budget;}
        clear();++attempts_;++epoch_;return Status::ok;
    }
    Status cancel(std::uint64_t epoch){
        if(epoch!=epoch_)return Status::stale;
        if(phase_!=Phase::open)return Status::terminal;
        terminate(Phase::cancelled);return Status::ok;
    }
    Status finish(std::uint64_t epoch,std::uint64_t now,Record& output){
        const auto s=admit(epoch,now);if(s!=Status::ok)return s;
        const auto r=decode({buffer_.data(),size_},plan_,recover_,output);
        terminate(r==Status::ok?Phase::committed:Phase::failed);return r;
    }
};
}
