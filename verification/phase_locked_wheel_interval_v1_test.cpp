#include "runtime/PhaseLockedWheelIntervalV1.hpp"
#include <cstdlib>
#include <iostream>
using oresforge::runtime::PhaseLockedWheelIntervalV1;
static void check(bool b) { if (!b) std::abort(); }
int main() {
  PhaseLockedWheelIntervalV1 i(5,10);
  check(i.valid());
  check(i.begin(5)==15);
  check(!i.begin(5));
  check(!i.poll(14) && i.pending());
  check(!i.poll(13) && i.pending());
  auto a=i.poll(15);
  check(a && a->index==1 && a->skipped==0 && a->release_ns==15);
  check(i.begin(39)==35);
  auto b=i.poll(45);
  check(b && b->index==4 && b->skipped==2 && b->release_ns==45);
  check(i.begin(45)==55 && i.cancel() && !i.cancel());
  check(!i.poll(55) && i.last_index()==4);
  check(i.begin(45)==55);
  auto c=i.poll(55);
  check(c && c->index==5 && c->skipped==0 && c->release_ns==55);
  check(i.begin(55)==65);
  i.close();
  check(!i.pending() && !i.poll(65) && !i.begin(65));
  PhaseLockedWheelIntervalV1 overflow(INT64_MAX-5,6);
  check(overflow.valid() && !overflow.begin(INT64_MAX-5));
  PhaseLockedWheelIntervalV1 invalid(0,0);
  check(!invalid.valid() && !invalid.begin(0));
  unsigned cases=0;
  for(std::uint64_t epoch=0;epoch<=3;epoch++)
    for(std::uint64_t period=1;period<=6;period++)
      for(std::uint64_t start=epoch;start<=epoch+20;start++)
        for(std::uint64_t now=start;now<=start+20;now++) {
          PhaseLockedWheelIntervalV1 cursor(epoch,period);
          auto deadline=cursor.begin(start);
          check(deadline.has_value());
          auto result=cursor.poll(now);
          if(now<*deadline) check(!result && cursor.pending());
          else {
            std::uint64_t index=1;
            while(epoch+(index+1)*period<=now) ++index;
            check(result && result->index==index && result->skipped==index-1 &&
                  result->release_ns==epoch+index*period && !cursor.pending());
            check(!cursor.poll(now));
          }
          ++cases;
        }
  check(cases==10584);
  std::cout<<"FORGE_PERIODIC_WHEEL_PASS cases="<<cases<<"\n";
}
