// Host witness for canonical source identity framing over admitted UTF-8 units.
// Does not parse SQL, validate arbitrary source, or integrate the native compiler.
#include <openssl/sha.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
static std::string hash(std::string_view s) {
    unsigned char bytes[SHA256_DIGEST_LENGTH];
    if(!SHA256(reinterpret_cast<const unsigned char*>(s.data()),s.size(),bytes))throw std::runtime_error("sha256");
    std::string hex; for(unsigned char b:bytes){hex+="0123456789abcdef"[b>>4];hex+="0123456789abcdef"[b&15];}return hex;
}
static std::string occurrence(const std::string& prefix,std::size_t start,std::size_t end){return hash(prefix+std::to_string(start)+"\n"+std::to_string(end)+"\n");}
int main(){
    const std::string decl="define schema alpha as define table a as pub val int id; end end\r\ndefine schema beta as define table a as pub val String? id; end end\n";
    const std::string b="sql<schema=beta>|\"select id from a where id='\xc3\xa9\xf0\x9f\x98\x80'\"|";
    unsigned cases=0;
    for(const std::string gap:{""," ","\t","\r\n"})for(bool trim:{false,true})for(const std::string quote:{"'","\"","|'","||`"}){
        const std::string close=quote.substr(quote.size()-1)+quote.substr(0,quote.size()-1);
        const std::string a="sql<schema=alpha,trim="+std::string(trim?"true":"false")+">"+quote+" \tselect id from a\r\n"+close;
        const std::string source=decl+gap+a+";"+gap+b+";";
        const std::string prefix="atto.checked-source-occurrence.v1\ndemo\nunit.atto\n"+hash(source)+"\n";
        const auto start=decl.size()+gap.size(),end=start+a.size(),next=end+1+gap.size();
        std::cout<<hash("atto.checked-source-snapshot.v1\n"+prefix)<<' '<<occurrence(prefix,start,end)<<' '<<occurrence(prefix,next,next+b.size())<<'\n';++cases;
    }
    if(cases!=32)throw std::runtime_error("fixture census");
}
