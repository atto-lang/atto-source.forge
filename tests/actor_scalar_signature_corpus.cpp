#include "atto/actor_scalar_signature.hpp"
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
using atto::forge::actor_signature::verify;
using atto::forge::actor_signature::Admission;
static void require(bool value,const char* msg){if(!value)throw std::runtime_error(msg);}
template<class F>static void rejects(F f){
    bool denied=false;try{(void)f();}catch(const std::runtime_error&){denied=true;}
    require(denied,"expected malformed header rejection");
}
static void controls(){
    const std::string a="namespace billing; declare pub actor Worker implements Api;";
    const std::string c="namespace billing; define pub contract Api for actor as mtd ping(int mut x,bool y): int; end";
    const std::string m="namespace billing; pub mtd (Worker self) ping(int mut a,bool b): int { return true; }";
    require(verify(a,c,m)==Admission::metadata_only,"metadata-only opaque body");
    require(verify(a,c,"namespace billing; pub mtd (Worker self) ping(int a,bool b): int { return 1; }")==Admission::signature_mismatch,"mutability");
    require(verify(a,c,"namespace billing; pub mtd (Worker self) ping(bool b,int mut a): int { return 1; }")==Admission::signature_mismatch,"order");
    require(verify(a,c,"namespace billing; pub mtd (Worker self) ping(int mut a): int { return 1; }")==Admission::signature_mismatch,"arity");
    rejects([&]{return verify("namespace billing; define pub actor Worker implements Api;",c,m);});
    rejects([&]{return verify(a,"namespace foreign; define pub contract Api for actor as mtd ping(int mut x,bool y): int; end",m);});
    rejects([&]{return verify(a,c,"namespace billing; pub mtd (Other self) ping(int mut a,bool b): int {return 1;}");});
    rejects([&]{return verify(a,c,"namespace billing; pub mtd (Worker self) ping(take! int a,bool b): int {return 1;}");});
    rejects([&]{return verify(a,c,"namespace billing; pub mtd (Worker self) ping(int mut a,bool a): int {return 1;}");});
    rejects([&]{return verify(a,c,"namespace billing; private mtd (Worker self) ping(int mut a,bool b): int {return 1;}");});
    rejects([&]{return verify(a,c,m+" extra");});
    rejects([&]{return verify(a,c,m.substr(0,m.size()-1));});
    rejects([&]{return verify(a,c,m+" /*");});
    rejects([&]{return verify(a,c,m+std::string(17000,' '));});
}
int main(){
    try{
        controls();
        std::string line;std::size_t cases=0,accepted=0,rejected=0;
        while(std::getline(std::cin,line)){
            std::istringstream head(line);
            std::size_t lengths[3]{};std::string extra;
            require(bool(head>>lengths[0]>>lengths[1]>>lengths[2])&&!(head>>extra),"invalid frame");
            std::string source[3];
            for(int i=0;i<3;++i){
                require(lengths[i]>0&&lengths[i]<=65536,"frame budget");
                source[i].resize(lengths[i]);
                require(bool(std::cin.read(source[i].data(),static_cast<std::streamsize>(lengths[i]))),"truncated frame");
            }
            const auto result=verify(source[0],source[1],source[2]);
            if(result==Admission::metadata_only){std::cout<<"accept_metadata_only\n";++accepted;}
            else{std::cout<<"reject\n";++rejected;}
            require(++cases<=3969,"case budget");
        }
        require(cases==3969&&accepted==63&&rejected==3906,"incomplete or incorrect corpus");
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
