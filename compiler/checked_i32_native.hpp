#pragma once
// Opt-in closed homogeneous i32 source profile. Bounded ASCII grammar;
// no imports, calls, effects, mutation, general AST conversion or i64 alias.
#include "include/atto/primitive_spelling.hpp"
#include <stdexcept>
#include <sstream>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <limits>
#include <optional>
#include <algorithm>
#include <array>

namespace oresforge::checked_i32_native {
enum class CheckedI32Op {Add,Subtract,Multiply};
enum class Cmp {ICMP_SLT,ICMP_SLE,ICMP_SGT,ICMP_SGE,ICMP_EQ,ICMP_NE};
inline Cmp inverse(Cmp c){switch(c){case Cmp::ICMP_SLT:return Cmp::ICMP_SGE;case Cmp::ICMP_SLE:return Cmp::ICMP_SGT;case Cmp::ICMP_SGT:return Cmp::ICMP_SLE;case Cmp::ICMP_SGE:return Cmp::ICMP_SLT;case Cmp::ICMP_EQ:return Cmp::ICMP_NE;case Cmp::ICMP_NE:return Cmp::ICMP_EQ;}throw std::logic_error("invalid comparison");}
inline Cmp swapped(Cmp c){switch(c){case Cmp::ICMP_SLT:return Cmp::ICMP_SGT;case Cmp::ICMP_SLE:return Cmp::ICMP_SGE;case Cmp::ICMP_SGT:return Cmp::ICMP_SLT;case Cmp::ICMP_SGE:return Cmp::ICMP_SLE;default:return c;}}
class Compiler {
    std::ostringstream out;
    unsigned slots=0,labels=0;
    unsigned slot(){if(slots>=512)reject("stack slot budget");return slots++;}
    static std::string mem(unsigned i){return "-"+std::to_string(4*(i+1))+"(%rbp)";}
    std::string label(){return ".Li32_"+std::to_string(labels++);}
    void load(unsigned i){out<<"  movl "<<mem(i)<<", %eax\n";}
    void store(unsigned i){out<<"  movl %eax, "<<mem(i)<<"\n";}
    void branch(const std::string& dest,unsigned i,bool zero){out<<"  cmpl $0, "<<mem(i)<<"\n  "<<(zero?"je ":"jne ")<<dest<<"\n";}
    std::vector<std::string_view> tokens;
    std::size_t at=0;
    std::unordered_map<std::string,unsigned> locals;
    static constexpr std::int64_t min=-2147483648LL, max=2147483647LL;
    struct Interval {std::int64_t lo=min,hi=max;};
    using Env=std::unordered_map<std::string,Interval>;
    using Path=std::optional<Env>;
    struct Scalar {unsigned ir;Interval r;std::string name;};
    struct Predicate {unsigned ir;Path yes,no;};
    bool static_profile;
    Path active=Env{};
    static Interval hull(Interval a,Interval b) {return {std::min(a.lo,b.lo),std::max(a.hi,b.hi)};}
    static Path join(Path a,const Path& b) {
        if(!a)return b;
        if(!b)return a;
        for(auto& item:*a)item.second=hull(item.second,b->at(item.first));
        return a;
    }
    Interval checked(std::int64_t lo,std::int64_t hi) const {
        if(!static_profile||!active)return {};
        if(lo<min||hi>max||lo>hi)throw std::runtime_error("E_CHECKED_I32_UNPROVEN");
        return {lo,hi};
    }
    Scalar arithmetic(CheckedI32Op op,Scalar a,Scalar rhs) {
        Interval r;
        if(static_profile&&active) {
            if(op==CheckedI32Op::Add)r=checked(a.r.lo+rhs.r.lo,a.r.hi+rhs.r.hi);
            else if(op==CheckedI32Op::Subtract)r=checked(a.r.lo-rhs.r.hi,a.r.hi-rhs.r.lo);
            else {
                const std::array<std::int64_t,4> p={a.r.lo*rhs.r.lo,a.r.lo*rhs.r.hi,a.r.hi*rhs.r.lo,a.r.hi*rhs.r.hi};
                const auto mm=std::minmax_element(p.begin(),p.end());r=checked(*mm.first,*mm.second);
            }
        }
        const auto dest=slot();load(a.ir);
        const char* opcode=op==CheckedI32Op::Add?"addl":op==CheckedI32Op::Subtract?"subl":"imull";
        out<<"  "<<opcode<<" "<<mem(rhs.ir)<<", %eax\n  jo .Li32_trap\n";store(dest);return {dest,r,{}};

    }
    static bool possible(Cmp op,Interval a,Interval rhs) {
        using C=Cmp;
        switch(op) {
            case C::ICMP_SLT:return a.lo<rhs.hi;
            case C::ICMP_SLE:return a.lo<=rhs.hi;
            case C::ICMP_SGT:return a.hi>rhs.lo;
            case C::ICMP_SGE:return a.hi>=rhs.lo;
            case C::ICMP_EQ:return a.lo<=rhs.hi&&rhs.lo<=a.hi;
            case C::ICMP_NE:return !(a.lo==a.hi&&rhs.lo==rhs.hi&&a.lo==rhs.lo);
            default:throw std::runtime_error("invalid i32 predicate");
        }
    }
    static Path restrict(Path p,const std::string& name,Cmp op,std::int64_t k) {
        using C=Cmp;
        auto& r=p->at(name);
        switch(op) {
            case C::ICMP_SLT:r.hi=std::min(r.hi,k-1);break;
            case C::ICMP_SLE:r.hi=std::min(r.hi,k);break;
            case C::ICMP_SGT:r.lo=std::max(r.lo,k+1);break;
            case C::ICMP_SGE:r.lo=std::max(r.lo,k);break;
            case C::ICMP_EQ:r.lo=std::max(r.lo,k);r.hi=std::min(r.hi,k);break;
            case C::ICMP_NE:if(r.lo==k)++r.lo;else if(r.hi==k)--r.hi;break;
            default:throw std::runtime_error("invalid i32 predicate");
        }
        return r.lo>r.hi?Path{}:p;
    }
    Path refine(Cmp op,const Scalar& a,const Scalar& rhs) const {
        if(!static_profile||!active)return active;
        if(!possible(op,a.r,rhs.r))return {};
        if(!a.name.empty()&&rhs.r.lo==rhs.r.hi)return restrict(active,a.name,op,rhs.r.lo);
        if(!rhs.name.empty()&&a.r.lo==a.r.hi)return restrict(active,rhs.name,swapped(op),a.r.lo);
        return active;
    }
    [[noreturn]] void reject(const char* detail) const {
        throw std::runtime_error(std::string("E_CHECKED_I32_SOURCE: ")+detail+" at token "+std::to_string(at));
    }
    static bool digit(char c) {return c>='0'&&c<='9';}
    static bool alpha(char c) {return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='_';}
    static bool word(char c) {return alpha(c)||digit(c);}
    static bool space(char c) {return c==' '||c=='\t'||c=='\r'||c=='\n';}
    void lex(std::string_view s) {
        if(s.size()>65536) reject("source budget");
        for(std::size_t i=0;i<s.size();) {
            if(space(s[i])) {++i;continue;}
            const auto start=i;
            if(alpha(s[i])) {while(i<s.size()&&word(s[i]))++i;}
            else if(digit(s[i])) {while(i<s.size()&&digit(s[i]))++i;}
            else if(i+1<s.size()&&(s.substr(i,2)=="<="||s.substr(i,2)==">="||s.substr(i,2)=="&&"||s.substr(i,2)=="||")) i+=2;
            else if(std::string_view("(){};:=+-*<>").find(s[i])!=std::string_view::npos) ++i;
            else reject("unsupported token");
            if(tokens.size()==512) reject("token budget");
            tokens.push_back(atto::forge::resolve_primitive(s.substr(start,i-start)));
        }
    }
    std::string_view peek() const {return at<tokens.size()?tokens[at]:std::string_view{};}
    bool take(std::string_view token) {if(peek()!=token)return false;++at;return true;}
    void need(std::string_view token) {if(!take(token))reject("unexpected token");}
    std::string name() {
        const auto t=peek();
        if(t.empty()||!alpha(t.front())||t=="pub"||t=="fnc"||atto::forge::primitive_name(t)||
           t=="const"||t=="return"||t=="do"||t=="if"||t=="then"||t=="else"||
           t=="fi"||t=="eq"||t=="neq"||t=="main") reject("invalid identifier");
        ++at;return std::string(t);
    }
    Scalar constant(std::int64_t v){const auto dest=slot();out<<"  movl $"<<v<<", "<<mem(dest)<<"\n";return {dest,{v,v},{}};}
    std::int64_t magnitude() {
        const auto t=peek();if(t.empty()||!digit(t.front()))reject("expected integer literal");
        std::int64_t v=0;
        for(char c:t) {
            if(!digit(c)||v>(2147483648LL-(c-'0'))/10)reject("integer literal out of range");
            v=v*10+c-'0';
        }
        ++at;return v;
    }
    Scalar primary(unsigned depth) {
        if(depth>32)reject("expression depth");
        if(take("-")) {
            if(!peek().empty()&&digit(peek().front())) return constant(-magnitude());
            auto operand=primary(depth+1);return arithmetic(CheckedI32Op::Subtract,constant(0),operand);
        }
        if(take("(")) {auto v=expr(depth+1);need(")");return v;}
        if(!peek().empty()&&digit(peek().front())) {
            const auto v=magnitude();if(v>max)reject("integer literal out of range");return constant(v);
        }
        auto n=name();const auto found=locals.find(n);
        if(found==locals.end())reject("unbound name");
        return {found->second,static_profile&&active?active->at(n):Interval{},n};
    }
    Scalar product(unsigned depth) {
        auto a=primary(depth);
        while(take("*")) {auto rhs=primary(depth);a=arithmetic(CheckedI32Op::Multiply,a,rhs);}
        return a;
    }
    Scalar expr(unsigned depth=0) {
        auto a=product(depth);
        while(peek()=="+"||peek()=="-") {
            const bool add=take("+");if(!add)need("-");
            auto rhs=product(depth);
            a=arithmetic(add?CheckedI32Op::Add:CheckedI32Op::Subtract,a,rhs);
        }
        return a;
    }
    Predicate comparison() {
        auto a=expr();const auto op=peek();
        Cmp pred;
        if(op=="<")pred=Cmp::ICMP_SLT;
        else if(op=="<=")pred=Cmp::ICMP_SLE;
        else if(op==">")pred=Cmp::ICMP_SGT;
        else if(op==">=")pred=Cmp::ICMP_SGE;
        else if(op=="eq")pred=Cmp::ICMP_EQ;
        else if(op=="neq")pred=Cmp::ICMP_NE;
        else reject("expected signed comparison");
        ++at;auto rhs=expr();const auto dest=slot();load(a.ir);
        const char* cc=pred==Cmp::ICMP_SLT?"l":pred==Cmp::ICMP_SLE?"le":pred==Cmp::ICMP_SGT?"g":pred==Cmp::ICMP_SGE?"ge":pred==Cmp::ICMP_EQ?"e":"ne";
        out<<"  cmpl "<<mem(rhs.ir)<<", %eax\n  set"<<cc<<" %al\n  movzbl %al, %eax\n";store(dest);
        return {dest,refine(pred,a,rhs),refine(inverse(pred),a,rhs)};
    }
    // Lazy RHS emits instructions behind the selected edge; only the chosen path writes the result slot.
    template<class Next>
    Predicate lazy(Predicate left,bool conjunction,Next next) {
        const auto dest=slot();const auto done=label();load(left.ir);store(dest);
        branch(done,left.ir,conjunction);active=conjunction?left.yes:left.no;
        auto value=next();load(value.ir);store(dest);out<<done<<":\n";
        return conjunction?Predicate{dest,value.yes,join(left.no,value.no)}:Predicate{dest,join(left.yes,value.yes),value.no};
    }
    Predicate conjunction() {
        auto a=comparison();
        while(take("&&"))a=lazy(a,true,[&]{return comparison();});
        return a;
    }
    Predicate condition() {
        auto a=conjunction();
        while(take("||"))a=lazy(a,false,[&]{return conjunction();});
        return a;
    }
    void terminal() {need("return");auto v=expr();need(";");load(v.ir);out<<"  leave\n  ret\n";}
public:
    explicit Compiler(std::string_view s,bool require_static=false):static_profile(require_static) {lex(s);}
    std::string compile() {
        need("pub");need("fnc");need("main");need("(");need("i32");auto param=name();
        need(")");need(":");need("i32");need("{");
        out<<".text\n.globl atto_i32_entry\n.type atto_i32_entry,@function\natto_i32_entry:\n  pushq %rbp\n  movq %rsp, %rbp\n  subq $2048, %rsp\n";
        const auto input=slot();out<<"  movl %edi, "<<mem(input)<<"\n";locals.emplace(param,input);active->emplace(param,Interval{});
        while(take("const")) {
            need("i32");auto n=name();if(locals.count(n))reject("duplicate binding");
            need("=");auto v=expr();need(";");locals.emplace(n,v.ir);active->emplace(n,v.r);
        }
        if(take("do")) {
            need("if");auto c=condition();need("then");
            const auto no=label();branch(no,c.ir,true);active=c.yes;terminal();out<<no<<":\n";active=c.no;
            if(take("else")) {terminal();need("fi");}
            else {need("fi");terminal();}
        } else terminal();
        need("}");if(at!=tokens.size())reject("trailing source");
        out<<".Li32_trap:\n  ud2\n.size atto_i32_entry, .-atto_i32_entry\n.section .note.GNU-stack,\"\",@progbits\n";
        return out.str();
    }
};
inline std::string compile(std::string_view s,bool require_static=false) {return Compiler(s,require_static).compile();}
} // namespace oresforge::checked_i32_native
