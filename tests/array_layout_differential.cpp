#include "atto/array_physical_layout.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace atto::forge::array_layout;
void require(bool v){if(!v)throw std::runtime_error("Forge layout differential mismatch");}
std::size_t cases=0,cells=0,quotas=0,padding=0;
void run(const std::vector<FieldSpec>& fields,std::uint64_t n,Kind kind,std::uint32_t lanes){
    const auto p=make_plan(fields,n,kind,lanes);require(p.has_value());
    std::uint64_t cursor=0,a=1;
    for(const auto& f:fields)a=std::max(a,f.alignment);
    const auto pad=[&](std::uint64_t align){while(cursor%align)++cursor;};
    const auto cell=[&](std::uint64_t r,std::size_t f){
        pad(fields[f].alignment);
        if(r<n){require(p->field_offset(f,r)==cursor);++cells;}
        cursor+=fields[f].bytes;
    };
    if(kind==Kind::aos){for(std::uint64_t r=0;r<n;++r){for(std::size_t f=0;f<fields.size();++f)cell(r,f);pad(a);}}
    else if(kind==Kind::soa){for(std::size_t f=0;f<fields.size();++f){pad(fields[f].alignment);for(std::uint64_t r=0;r<n;++r)cell(r,f);}}
    else{for(std::uint64_t t=0;t<(n+lanes-1)/lanes;++t){for(std::size_t f=0;f<fields.size();++f)for(std::uint32_t l=0;l<lanes;++l)cell(t*lanes+l,f);pad(a);}}
    const auto extent=cursor;pad(a);if(cursor!=extent)++padding;
    require(p->allocation_bytes==cursor&&p->occupied_bytes==extent&&p->allocation_alignment==a);
    require(!p->field_offset(0,n)&&!p->field_offset(fields.size(),0));
    if(cursor){
        require(make_plan(fields,n,kind,lanes,cursor,cursor).has_value());
        require(!make_plan(fields,n,kind,lanes,cursor-1,cursor));
        require(!make_plan(fields,n,kind,lanes,cursor,cursor-1));
        quotas+=3;
    }
    ++cases;
}
int main(){
    for(auto widths:std::vector<std::vector<std::uint64_t>>{{1,2,8},{1,2,4,8}}){
        do{
            std::vector<FieldSpec> fields;for(auto w:widths)fields.push_back({w,w});
            for(std::uint64_t n:{0,1,2,3,5,7,8,9,17,33}){
                run(fields,n,Kind::aos,1);run(fields,n,Kind::soa,1);
                for(std::uint32_t w=1;w<=1024;w*=2)run(fields,n,Kind::aosoa,w);
            }
        }while(std::next_permutation(widths.begin(),widths.end()));
    }
    const std::vector<FieldSpec> shape{{1,1},{8,8},{2,2}};
    std::size_t admitted=0,denied=0;
    for(std::uint32_t w=0;w<=1025;++w){
        const bool expected=w!=0&&w<=1024&&(w&(w-1))==0;
        const auto p=make_plan(shape,5,Kind::aosoa,w);require(bool(p)==expected);
        if(expected)++admitted;else ++denied;
    }
    auto padded=make_plan({{8,8},{1,1}},1,Kind::soa);
    require(padded && padded->occupied_bytes==9 && padded->allocation_bytes==16);
    padded->fields[1].offset=9;
    require(!padded->field_offset(1,0));
    padded->occupied_bytes=17;
    require(!padded->field_offset(0,0));
    require(cases==3900&&admitted==11&&denied==1015);
    std::cout<<"FORGE_LAYOUT_PASS cases="<<cases<<" cells="<<cells<<" quotas="<<quotas<<" trailing_padding="<<padding<<" admitted="<<admitted<<" denied="<<denied<<'\n';
}
