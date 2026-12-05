#include "atto/checked_atomic_i64_v1.hpp"
#include <algorithm>
#include <array>
#include <barrier>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>
using namespace atto::forge;
using S=AtomicStatus;
using Cell=CheckedAtomicI64CellV1;
static void require(bool v){if(!v)std::abort();}
static void matrix(){
  const std::array<const char*,5> allowed{"10000","11000","10000","11000","11001"};
  for(int s=-1;s<=5;s++)for(int f=-1;f<=5;f++){
    Cell c(42);const bool ok=s>=0&&s<5&&f>=0&&f<5&&allowed[static_cast<std::size_t>(s)][f]=='1';
    const auto r=c.compare_exchange(41,99,s,f);
    require(r.status==(ok?S::mismatch:S::invalid_order));
    if(ok)require(r.observed==42);
    require(c.load().observed==42);
    const auto t=c.compare_exchange(42,7,s,f);
    require(t.status==(ok?S::ok:S::invalid_order));
    if(ok)require(t.observed==42);
    require(c.load().observed==(ok?7:42));
  }
  for(int o=-1;o<=5;o++){
    Cell c(6);
    require(c.load(o).status==((o==0||o==1||o==4)?S::ok:S::invalid_order));
    const bool store=o==0||o==2||o==4;
    require(c.store(7,o)==(store?S::ok:S::invalid_order));
    require(c.load().observed==(store?7:6));
    require(c.store(6)==S::ok);
    if(o>=0&&o<=4){
      require(c.fetch_and(3,o).observed==6&&c.load().observed==2);
      require(c.fetch_or(4,o).observed==2&&c.load().observed==6);
      require(c.fetch_xor(3,o).observed==6&&c.load().observed==5);
      require(c.swap(0,o).observed==5&&c.load().observed==0);
      require(c.fetch_sub(INT64_MIN,o).status==S::overflow&&c.load().observed==0);
      require(c.store(INT64_MIN)==S::ok);
      require(c.fetch_sub(INT64_MIN,o).observed==INT64_MIN&&c.load().observed==0);
      require(c.store(INT64_MAX)==S::ok);
      require(c.fetch_add(1,o).status==S::overflow&&c.load().observed==INT64_MAX);
      require(c.store(INT64_MIN)==S::ok);
      require(c.fetch_sub(1,o).status==S::overflow&&c.load().observed==INT64_MIN);
    }else{
      for(auto r:{c.fetch_add(3,o),c.fetch_sub(3,o),c.fetch_and(3,o),c.fetch_or(3,o),c.fetch_xor(3,o),c.swap(3,o)})require(r.status==S::invalid_order);
      require(c.load().observed==6);
    }
  }
  std::cout<<"PASS 49 CAS order pairs and scalar boundaries\n";
}
static void race(bool add){
  constexpr int n=4,cap=4096,attempts=2048;
  const i64 start=add?INT64_MAX-cap:INT64_MIN+cap,limit=add?INT64_MAX:INT64_MIN;
  Cell c(start);std::barrier gate(n);
  std::array<std::vector<i64>,n> receipts;std::array<int,n> failures{};
  std::vector<std::thread> threads;
  for(int i=0;i<n;i++)threads.emplace_back([&,i]{
    auto id=static_cast<std::size_t>(i);gate.arrive_and_wait();
    for(int j=0;j<attempts;j++){
      const auto r=add?c.fetch_add(1,(i+j)%5):c.fetch_sub(1,(i+j)%5);
      if(r.status==S::ok)receipts[id].push_back(r.observed);
      else {require(r.status==S::overflow&&c.load().observed==limit);failures[id]++;}
    }
  });
  for(auto& t:threads)t.join();
  std::vector<i64> all;int rejected=0;
  for(std::size_t i=0;i<n;i++){all.insert(all.end(),receipts[i].begin(),receipts[i].end());rejected+=failures[i];}
  std::sort(all.begin(),all.end());
  require(all.size()==cap&&rejected==n*attempts-cap&&c.load().observed==limit);
  for(int i=0;i<cap;i++)require(all[static_cast<std::size_t>(i)]==(add?start+i:limit+1+i));
  std::cout<<"PASS "<<(add?"add":"sub")<<": "<<cap<<" unique successes, "<<rejected<<" overflow rejections\n";
}
int main(){matrix();race(true);race(false);}
