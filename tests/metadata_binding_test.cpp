#include "atto/metadata_binding.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <iostream>
using atto::forge::MetadataBinding;
template<class F> void rejects(F f){bool rejected=false;try{f();}catch(const std::exception&){rejected=true;}assert(rejected);}
int main(){
    // An unrelated valid descriptor must not be implicitly claimed.
    int p[2];assert(::pipe(p)==0);
    auto fallback=MetadataBinding::resolve();assert(!fallback.dedicated()&&fallback.fd()==2);
    auto alias=MetadataBinding::resolve(2);assert(!alias.dedicated()&&alias.fd()==2);
    rejects([]{(void)MetadataBinding::resolve(0);});rejects([]{(void)MetadataBinding::resolve(1);});
    rejects([&]{(void)MetadataBinding::resolve(p[0]);});
    const int dup_err=::fcntl(2,F_DUPFD_CLOEXEC,3);assert(dup_err>=3);
    rejects([&]{(void)MetadataBinding::resolve(dup_err);});assert(::close(dup_err)==0);
    int pinned=-1;
    {
        auto binding=MetadataBinding::resolve(p[1]);assert(binding.dedicated());
        pinned=binding.fd();assert(pinned!=p[1]&&(::fcntl(pinned,F_GETFD)&FD_CLOEXEC));
        assert(::close(p[1])==0);
        // The owned duplicate survives closure/reuse of the original number.
        auto moved=std::move(binding);assert(moved.fd()==pinned);
        assert(::write(moved.fd(),"meta",4)==4);
        char buffer[4];assert(::read(p[0],buffer,4)==4);
        assert(std::string_view(buffer,4)=="meta");
    }
    assert(::fcntl(pinned,F_GETFD)==-1&&errno==EBADF);
    assert(::close(p[0])==0);
    rejects([&]{(void)MetadataBinding::resolve(pinned);});
    std::cout<<"POSIX_METADATA_BINDING_PASS\n";
}
