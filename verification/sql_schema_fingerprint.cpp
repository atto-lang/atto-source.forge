// Host-only canonical logical-schema fingerprint witness; not compiler schema admission.
#include <algorithm>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#include <openssl/sha.h>
struct Column { std::string name,kind; bool nullable,has_default; };
struct Table { std::string name; std::vector<Column> columns; };
static void require(bool ok) { if(!ok) throw std::runtime_error("witness failed"); }
static std::string digest(const std::string& bytes) {
    unsigned char out[SHA256_DIGEST_LENGTH];
    require(SHA256(reinterpret_cast<const unsigned char*>(bytes.data()),bytes.size(),out)!=nullptr);
    std::string hex;for(unsigned char b:out){hex+="0123456789abcdef"[b>>4];hex+="0123456789abcdef"[b&15];}return hex;
}
static std::string fingerprint(std::vector<Table> tables) {
    if(tables.empty()||tables.size()>128)throw std::invalid_argument("table budget");
    std::sort(tables.begin(),tables.end(),[](const auto& a,const auto& b){return a.name<b.name;});
    std::string frame;
    auto field=[&](const std::string& s){frame+=std::to_string(s.size())+":"+s;};
    field("atto.sql.logical-schema.v1");field(std::to_string(tables.size()));
    std::set<std::string> names;
    for(const auto& t:tables){
        if(!names.insert(t.name).second||t.columns.empty()||t.columns.size()>256)throw std::invalid_argument("table");
        field(t.name);field(std::to_string(t.columns.size()));
        std::set<std::string> cols;
        for(const auto& c:t.columns){
            if(!cols.insert(c.name).second||(c.kind!="INT"&&c.kind!="TEXT"&&c.kind!="BOOL"&&c.kind!="FLOAT"))throw std::invalid_argument("column");
            field(c.name);field(c.kind);field(c.nullable?"1":"0");field(c.has_default?"1":"0");
        }
    }
    return digest(frame);
}
static void reject(std::vector<Table> t){try{(void)fingerprint(t);}catch(const std::invalid_argument&){return;}throw std::runtime_error("bad schema accepted");}
int main(){
    Table a{"a",{{"id","INT",false,false}}},b{"a",{{"id","TEXT",true,false}}};
    require(fingerprint({a})=="0cfc6fd329570b1cf44fe61b0dd79787391ac563039f74cd78f0cbe2ae540f5c");
    require(fingerprint({b})=="10884fd4071d101472ad6f6a73c090aa5d811aad4a257815cb7fa359914937a7");
    std::set<std::string> hashes;unsigned count=0;
    for(const std::string k:{"INT","TEXT","BOOL","FLOAT"})for(bool n:{false,true})for(bool d:{false,true}){
        Table x{"a",{{"id",k,n,d},{"label","TEXT",true,false}}},y{"b",{{"id","INT",false,false}}};
        auto h=fingerprint({x,y});require(h==fingerprint({y,x}));require(hashes.insert(h).second);
        std::reverse(x.columns.begin(),x.columns.end());require(hashes.insert(fingerprint({x,y})).second);++count;
    }
    reject({});reject({a,a});reject({Table{"a",{}}});reject({Table{"a",{{"id","INT",false,false},{"id","TEXT",true,false}}}});reject({Table{"a",{{"id","UNKNOWN",false,false}}}});
    std::cout<<count<<" type/null/default combinations, "<<hashes.size()<<" distinct column-order digests, two Java known answers and five negative controls\n";
}
