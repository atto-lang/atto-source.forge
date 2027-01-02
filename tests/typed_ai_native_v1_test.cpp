#include "atto/ai/typed_decode_v1.hpp"
#include <cstdlib>
#include <cstdio>
#include <new>
#include <cstring>
using namespace atto::ai;
static bool forbid_alloc=false;
void* operator new(std::size_t n){if(forbid_alloc)std::abort();if(auto p=std::malloc(n))return p;throw std::bad_alloc();}
void* operator new[](std::size_t n){return ::operator new(n);}
void operator delete(void* p) noexcept{std::free(p);}
void operator delete[](void* p) noexcept{std::free(p);}
void operator delete(void* p,std::size_t) noexcept{std::free(p);}
void operator delete[](void* p,std::size_t) noexcept{std::free(p);}
static unsigned checks=0;
#define CHECK(x) do{++checks;if(!(x)){std::fprintf(stderr,"failed line %d: %s\n",__LINE__,#x);std::abort();}}while(false)
static constexpr Field fields[]={{"age",Kind::integer},{"name",Kind::string},{"active",Kind::boolean}};
static constexpr std::string_view good=R"({"name":"Alice","active":true,"age":42})";
int main(){
    forbid_alloc=true;const Plan plan(fields,3);Record out{};
    CHECK(decode(good,plan,false,out)==Status::ok);
    CHECK(out.count==3&&out.values[0].integer==42&&out.values[2].boolean);
    CHECK(std::string_view(out.values[1].string.data(),out.values[1].length)=="Alice");
    CHECK(decode(R"({"age":-9223372036854775808,"name":"\uD83D\uDE00","active":false})",plan,false,out)==Status::ok);
    CHECK(out.values[0].integer==INT64_MIN&&out.values[1].length==4);
    CHECK(decode(R"({"age":9223372036854775807,"name":"\u0000","active":true})",plan,false,out)==Status::ok);
    CHECK(out.values[0].integer==INT64_MAX&&out.values[1].length==1&&out.values[1].string[0]==0);
    for(auto bad:{R"({})",R"({"age":1,"age":2,"name":"x","active":true})",R"({"age":1,"\u0061ge":2,"name":"x","active":true})",R"({"age":9223372036854775808,"name":"x","active":true})",R"({"age":-9223372036854775809,"name":"x","active":true})",R"({"age":01,"name":"x","active":true})",R"({"age":1.2,"name":"x","active":true})",R"({"age":1e1,"name":"x","active":true})",R"({"age":"1","name":"x","active":true})",R"({"age":1,"name":"\uD800","active":true})",R"({"age":1,"name":"\uDC00","active":true})",R"({"age":1,"name":"\uD800\u0000","active":true})",R"({"age":1,"name":"x","active":null})",R"({"age":1,"name":"x","active":true,})",R"({"age":1,"name":"x","active":true}x)",R"({"age":1,"name":"x","active":true)",R"({"age":1,"name":"x","extra":true})","{\"age\":1,\"name\":\"\xc0\x80\",\"active\":true}","{\"age\":1,\"name\":\"\xed\xa0\x80\",\"active\":true}","{\"age\":1,\"name\":\"\xf4\x90\x80\x80\",\"active\":true}"}){
        CHECK(decode(bad,plan,false,out)!=Status::ok);CHECK(out.values[0].integer==INT64_MAX);
    }
    CHECK(decode(R"({"age":1,"name":"x","active":true,})",plan,true,out)==Status::ok&&out.repaired);
    CHECK(decode(R"({"age":1,"name":"x",})",plan,true,out)!=Status::ok);
    constexpr Field duplicate[]={{"age",Kind::integer},{"age",Kind::string}};
    CHECK(decode(good,Plan(duplicate,2),false,out)==Status::schema);
    CHECK(decode(good,Plan(nullptr,3),false,out)==Status::schema);
    for(std::size_t split=1;split<good.size();++split){
        Request r(plan,false,max_input,2,1,100);
        CHECK(r.append(1,0,good.substr(0,split))==Status::ok);
        CHECK(r.append(1,1,good.substr(split))==Status::ok);
        CHECK(r.finish(1,2,out)==Status::ok);
        CHECK(out.values[0].integer==42&&r.phase()==Phase::committed);
        CHECK(r.cancel(1)==Status::terminal);
    }
    for(std::size_t n=0;n<good.size();++n)CHECK(decode(good.substr(0,n),plan,false,out)!=Status::ok);
    std::array<char,128> mutation{};
    for(std::size_t i=0;i<good.size();++i)for(unsigned b=0;b<256;++b){
        std::memcpy(mutation.data(),good.data(),good.size());mutation[i]=static_cast<char>(b);
        Record before{};before.count=99;
        auto s=decode({mutation.data(),good.size()},plan,false,before);
        CHECK(s==Status::ok?before.count==3:before.count==99);
    }
    Request retry(plan,false,good.size(),64,2,100);
    CHECK(retry.append(1,2,"{")==Status::ok);
    CHECK(retry.retry(1,3)==Status::ok&&retry.epoch()==2&&retry.used()==1);
    CHECK(retry.append(1,4,good)==Status::stale);
    CHECK(retry.append(2,4,good)==Status::budget&&retry.phase()==Phase::failed);
    Request cancel(plan,false,max_input,2,1,100);
    CHECK(cancel.append(1,0,good)==Status::ok);CHECK(cancel.cancel(1)==Status::ok);
    CHECK(cancel.finish(1,1,out)==Status::terminal&&cancel.phase()==Phase::cancelled);
    Request timeout(plan,false,max_input,2,1,100);
    CHECK(timeout.append(1,99,good)==Status::ok);
    CHECK(timeout.finish(1,100,out)==Status::terminal&&timeout.phase()==Phase::timed_out);
    Request invalid(plan,false,0,1,1,100);CHECK(invalid.phase()==Phase::failed);
    // The request owns a descriptor copy. No swapping schema/repair rules at finish.
    char name[]="age";Field tmp[]={{name,Kind::integer},{"name",Kind::string},{"active",Kind::boolean}};
    Plan mutable_source(tmp,3);Request bound(mutable_source,false,max_input,2,1,100);
    name[0]='x';mutable_source=Plan(nullptr,0);
    CHECK(bound.append(1,0,good)==Status::ok);CHECK(bound.finish(1,1,out)==Status::ok);
    // Independently model all length-five histories over seven commands.
    // 7^5 histories compare status, epoch, credit and phase after each command.
    for(unsigned history=0;history<16807;++history){
        Request r(plan,false,good.size()+1,3,2,100);
        Phase phase=Phase::open;unsigned epoch=1,attempts=1,chunks=0;
        std::size_t used=0;unsigned current=0,word=history;
        for(unsigned step=0;step<5;++step){
            unsigned cmd=word%7;word/=7;
            Status expected=Status::ok,actual;
            if(cmd==4)expected=Status::stale;
            else if(phase!=Phase::open)expected=Status::terminal;
            else if(cmd==6){phase=Phase::timed_out;expected=Status::terminal;}
            else if(cmd==3)phase=Phase::cancelled;
            else if(cmd==2){
                if(attempts==2||used==good.size()+1||chunks==3){phase=Phase::failed;expected=Status::budget;}
                else{++attempts;++epoch;current=0;}
            }else if(cmd==5){
                if(current==1)phase=Phase::committed;
                else{phase=Phase::failed;expected=Status::syntax;}
            }else{
                const auto n=cmd==0?good.size():1u;
                if(chunks==3||n>good.size()+1-used){phase=Phase::failed;expected=Status::budget;}
                else{used+=n;++chunks;current=current==0&&cmd==0?1u:2u;}
            }
            const auto e=r.epoch();Record result{};result.count=99;
            switch(cmd){
              case 0:actual=r.append(e,step,good);break;
              case 1:actual=r.append(e,step,"{");break;
              case 2:actual=r.retry(e,step);break;
              case 3:actual=r.cancel(e);break;
              case 4:actual=r.append(0,step,good);break;
              case 5:actual=r.finish(e,step,result);break;
              default:actual=r.append(e,100,good);break;
            }
            // Failed final parse may return a detailed syntax/type/field error.
            CHECK(actual==expected||(cmd==5&&expected==Status::syntax&&
                (actual==Status::field||actual==Status::type)));
            CHECK(r.phase()==phase&&r.used()==used&&r.epoch()==epoch);
            CHECK(result.count==(cmd==5&&actual==Status::ok?3u:99u));
        }
    }
    forbid_alloc=false;
    std::printf("NATIVE_HOST_CHECKS=%u request_bytes=%zu record_bytes=%zu plan_bytes=%zu\n",checks,sizeof(Request),sizeof(Record),sizeof(Plan));
}
