import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,existsSync} from 'node:fs';
import {spawnSync} from 'node:child_process';

const lines=file=>readFileSync(file,'utf8').trim().split('\n');
const results=lines('calls');
assert.equal(results.length,80);
assert.deepEqual(lines('rejected').sort(),['E_BORROW','E_BORROW','E_BORROW','E_MOVED']);
const checks=[];
function check(index,limit,status,value){
  checks.push(`{atto_forge_array_${index},${limit},${status},${value},${index}}`);
}
results.forEach((v,i)=>{
  assert.ok(existsSync('Guest'+i+'.s'));
  assert.match(v,/^(42|7)$/);
  check(i,1048576,0,v);
});
let id=results.length;
function emit(text,error){
  const source='case.atto',file='Guest'+id+'.s';
  writeFileSync(source,text);
  const p=spawnSync(process.env.FORGE_EMITTER,[source,'-o',file],{encoding:'utf8',timeout:15000});
  assert.ifError(p.error);
  assert.equal(p.status,error?1:0,p.stderr);
  if(error){
    assert.ok(p.stderr.includes(error),p.stderr);
    assert.ok(!existsSync(file));
  }else return id++;
}
const sample=emit('pub fnc main(): int { val a = [1.5]; if a[0] eq 1.5 do return 42; fi return 1; }');
check(sample,32,0,42);
for(const n of [0,31,1048577])check(sample,n,3,-777);
for(const i of ['-1','1','4294967296','9223372036854775807']){
  const j=emit('fnc read_at(Array<float> a, int i): int { if a[i] eq 1.5 do return 42; fi return 1; } pub fnc main(): int { val a = [1.5]; return read_at(a,'+i+'); }');
  check(j,32,10,-777);
}
check(emit('pub fnc main(): int { val a = [1.0]; let int i = 9223372036854775807; return i + a.size; }'),32,1,-777);
check(emit('pub fnc main(): int { val a = [1.0]; val b = [2.0]; a.add(3.0); if a[1] neq 3.0 || b[0] neq 2.0 do return 1; fi return 42; }'),128,0,42);
check(emit('pub fnc main(): int { val a = [1.0]; let int i = 4294967296; a[i] = 0.0; return 0; }'),32,10,-777);
check(emit('pub fnc main(): int { val a = [1.0]; val b = [2.0]; a.add(3.0); return a.size; }'),79,3,-777);
emit('fnc recurse(int x): int { return recurse(x); } pub fnc main(): int { val a = [1.0]; return recurse(a.size); }','E_ARRAY_IR');
emit('pub fnc main(): int { val a = [1.0]; stdio.println(a.size); return 0; }','E_CHECKED_IR_PROFILE');
const declarations=Array.from({length:id},(_,i)=>'extern "C" std::int64_t atto_forge_array_'+i+'(Frame*) noexcept;');
writeFileSync('test.cpp',`
#include "frame.hpp"
#include <cstdio>
#include <cstring>
using namespace oresforge::dense;
${declarations.join('\n')}
struct Case { Entry entry; int limit,status; std::int64_t value; int id; };
static const Case cases[]={
${checks.join(',\n')}
};
int main(){
  static std::uint8_t storage[1048579];
  for(int repeat=0;repeat<2;++repeat) {
    for(const auto& c:cases) {
      std::memset(storage,0xA5,sizeof(storage));
      std::int64_t result=-777;
      const int code=run(c.entry,storage+1,c.limit,&result);
      if(code!=c.status || result!=c.value || storage[0]!=0xA5 || storage[c.limit+1]!=0xA5) {
        std::fprintf(stderr,"guest %d limit %d got %d %lld\\n",c.id,c.limit,code,static_cast<long long>(result));
        return 1;
      }
    }
  }
  std::int64_t result=77;
  if (run(cases[0].entry,storage,-1,&result)!=3 || result!=77 ||
      run(cases[0].entry,nullptr,32,&result)!=3 || result!=77 ||
      run(cases[0].entry,storage,32,nullptr)!=3) return 2;
  std::puts("FP64_FORGE_ARRAY_PASS dense=74 tape=6 controls=12 denials=6 invocations=${2*checks.length} invalid_abi=3");
}
`);
