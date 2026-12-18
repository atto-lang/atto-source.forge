#include "OwnerScopeSignalV1.hpp"
#include <cassert>
#include <thread>
#include <atomic>
#include <iostream>
#include <mutex>
using oresforge::runtime::OwnerScopeSignalV1;
// Independent gate harness: not the Forge actor owner itself.
int main() {
  unsigned admitted=0, denied=0;
  for(unsigned i=0;i<512;++i) {
    OwnerScopeSignalV1 scope; auto h=scope.handle();
    std::atomic<bool> start{false}; std::mutex gate;
    unsigned existing=1, new_frames=0;
    std::thread worker([&]{while(!start.load()) std::this_thread::yield(); std::lock_guard<std::mutex> lock(gate); if(scope.admits()) ++new_frames;});
    std::thread signal([&]{while(!start.load()) std::this_thread::yield(); assert(h.cancel());});
    start.store(true); worker.join(); signal.join();
    assert(!scope.admits() && existing==1 && new_frames<=1);
    new_frames ? ++admitted : ++denied;
    {std::lock_guard<std::mutex> lock(gate); assert(!scope.admits()); existing--; new_frames=0;}
    assert(existing==0 && new_frames==0); scope.finish(); assert(!h.cancel());
    OwnerScopeSignalV1 replacement; assert(replacement.admits() && !h.cancel());
  }
  for(unsigned i=0;i<512;++i) {
    OwnerScopeSignalV1 scope; auto h=scope.handle();
    std::atomic<bool> start{false};
    std::thread a([&]{while(!start.load())std::this_thread::yield(); scope.finish();});
    std::thread b([&]{while(!start.load())std::this_thread::yield(); (void)h.cancel();});
    start.store(true);a.join();b.join(); assert(!scope.admits() && !h.cancel());
  }
  std::cout<<"gate_races=512 exit_races=512 admission_first="<<admitted<<" cancellation_first="<<denied<<'\n';
}
