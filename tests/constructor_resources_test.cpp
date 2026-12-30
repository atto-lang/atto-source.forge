#include "../compiler/ConstructorResources.hpp"
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#ifdef __linux__
#include <dirent.h>
#endif
using namespace oresforge::constructor_rank;
using Slots = std::span<const std::size_t>;
static void check(bool ok) { if (!ok) std::abort(); }
static std::vector<std::string> logbook;
struct Handle {
    std::size_t slot;
    std::FILE* file;
    explicit Handle(std::size_t s) : slot(s), file(std::tmpfile()) { check(file != nullptr); }
    Handle(const Handle&) = delete;
    ~Handle() {
        check(std::fclose(file) == 0);
        logbook.push_back("D" + std::to_string(slot));
    }
};
using Owner = oresforge::constructor_resources::Resources<Handle>;

#ifdef __linux__
static int descriptor_count() {
    auto dir=opendir("/proc/self/fd");
    check(dir!=nullptr);
    int count=0;
    while (readdir(dir)) ++count;
    check(closedir(dir)==0);
    return count;
}
#endif
int main() {
#ifdef __linux__
    const auto baseline=descriptor_count();
#endif
    std::array<Edge,4> edges{std::nullopt,0,std::nullopt,1};
    Certificate proof;
    check(certify(edges,proof) == Error::none);
    std::size_t first[]{2,0}, last[]{3,1};
    std::array<Slots,4> layout{last,Slots{},Slots{},first};
    for (std::size_t stop=0; stop<=7; ++stop) {
        logbook.clear();
        auto event = [&](std::string value) {
            logbook.push_back(value);
            return logbook.size() != stop+1;
        };
        auto owner=Owner::construct(edges,proof,3,4,layout,
            [&](auto frame,auto slot) -> std::unique_ptr<Handle> {
                if (!event("A"+std::to_string(frame)+"."+std::to_string(slot))) return nullptr;
                return std::make_unique<Handle>(slot);
            },[&](auto frame){return event("C"+std::to_string(frame));});
        check(bool(owner)==(stop==7));
        if (owner) {
            for (unsigned i=0;i<4;++i) check(owner->get(i) && owner->get(i)->slot==i);
            check(!owner->get(4));
            logbook.push_back("P");
            owner.reset();
        }
        std::size_t cursor=stop+1;
        for (auto i=stop;i>0;--i) {
            const auto& s=logbook.at(i-1);
            if (s.front()=='A') check(logbook.at(cursor++)=="D"+s.substr(3));
        }
        check(cursor==logbook.size());
#ifdef __linux__
        check(descriptor_count()==baseline);
#endif
        std::cout<<"TRACE "<<stop<<' ';
        for (std::size_t i=0;i<cursor;++i) std::cout<<(i?",":"")<<logbook[i];
        std::cout<<'\n';
    }

    auto deny=[&](std::size_t entry,std::size_t width){
        check(!Owner::construct(edges,proof,entry,width,layout,
            [](auto,auto)->std::unique_ptr<Handle>{std::abort();},
            [](auto)->bool{std::abort();}));
    };
    deny(4,4); deny(3,65); deny(3,5); deny(3,3);
    last[0]=2; deny(3,4); last[0]=3;
    edges[2]=2; deny(3,4); edges[2].reset();
    proof.ranks[3]=0; deny(3,4);
    proof.count=65; deny(3,4);

    std::array<Edge,64> chain{};
    std::array<std::size_t,64> keys{};
    std::array<Slots,64> fields{};
    for (unsigned i=0;i<64;++i) {
        if (i) chain[i]=i-1;
        keys[i]=i; fields[i]=Slots(&keys[i],1);
    }
    for (bool fail : {true,false}) {
        chain[63]=62; keys[0]=0;
        check(certify(chain,proof)==Error::none);
        logbook.clear();
        auto result=Owner::construct(chain,proof,63,64,fields,
            [&](auto frame,auto slot){
                check(frame==slot);
                chain[63]=63; keys[0]=80; // original inputs are no longer authoritative
                return std::make_unique<Handle>(slot);
            },[&](auto frame){return !fail || frame!=0;});
        check(bool(result)!=fail);
        result.reset();
        check(logbook.size()==64);
        for (unsigned i=0;i<64;++i) check(logbook[i]=="D"+std::to_string(i));
    }
#ifdef __cpp_exceptions
    logbook.clear();
    check(certify(edges,proof)==Error::none);
    try {
        auto result=Owner::construct(edges,proof,3,4,layout,
            [](auto,auto slot){return std::make_unique<Handle>(slot);},
            [](auto frame){if (frame==1) throw 42; return true;});
        std::abort();
    } catch (int e) { check(e==42); }
    check(logbook==std::vector<std::string>{"D0","D2"});
#endif
#ifdef __linux__
    check(descriptor_count()==baseline);
#endif
}
