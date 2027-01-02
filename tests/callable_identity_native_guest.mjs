// Actual emitted x86-64 assembly, independently linked and executed.
import assert from 'node:assert/strict';
import {mkdtempSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
assert.equal(process.argv.length,3);
const compiler=resolve(process.argv[2]), cc=process.env.CC||'cc';
const dir=mkdtempSync(join(tmpdir(),'forge-neutral-identity-'));
const file=join(dir,'guest.atto');
function run(cmd,args) {
  const r=spawnSync(cmd,args,{cwd:dir,encoding:'utf8',timeout:60000,maxBuffer:8<<20});
  assert.ifError(r.error);assert.equal(r.signal,null);return r;
}
function ok(cmd,args){const r=run(cmd,args);assert.equal(r.status,0,r.stderr);return r.stdout;}
const positives=[
 ['fnc main():int { return 0+42; }',42,0],
 ['fnc main():int { return 42+0; }',42,0],
 ['fnc main():int { const a=0+7; const b=0+a; return 0+b; }',7,0],
 ['fnc f(int a,int b):int { return a*10+b; } fnc main():int { return 0+f(b:2,a:4); }',42,0],
 ['fnc main():int { if true && (false || true) then return 42; fi return 0; }',42,0],
 ['fnc main():int { if false && (Integer.div_trunc(1,0)==0) then return 1; fi return 2; }',2,0],
 ['fnc main():int { if true || (Integer.div_trunc(1,0)==0) then return 42; fi return 0; }',42,0],
 ['fnc main():int { return 0+(Integer.div_trunc(1,0)); }',0,65538],
 ['fnc main():int { return (9223372036854775807+1)+0; }',0,65537],
 ['fnc main():int { if true && (Integer.div_trunc(1,0)==0) then return 1; fi return 2; }',0,65538],
 ['fnc main():int { if false || (Integer.div_trunc(1,0)==0) then return 1; fi return 2; }',0,65538],
 ['fnc main():int { return 0+(-9223372036854775808); }',-9223372036854775808n,0],
 ['fnc main():int { return 9223372036854775807+0; }',9223372036854775807n,0],
];
const negatives=[
 'fnc main():int { return 0+unknown(1); }',
 'fnc f(int x):int{return x;} fnc main():int {return 0+f();}',
 'fnc f():bool{return true;} fnc main():int {return 0+f();}',
 'fnc main():int { return 0+true; }',
 'fnc f(bool x):int{return 0+x;} fnc main():int{return f(true);}',
 'fnc main():int{return 1'+'+0'.repeat(256)+';}',
];
let linked=0;
try{
 for(const [source,value,effect] of positives){
  writeFileSync(file,source);
  const asm=ok(compiler,['emit-call-asm','x86_64',file]);
  assert.ok(asm.trim());assert.equal(ok(compiler,['emit-call-asm','x86_64',file]),asm);
  writeFileSync(join(dir,'guest.s'),asm);
  const literal=BigInt(value)===-9223372036854775808n?'INT64_MIN':String(value)+'LL';
  writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome{int64_t value;uint64_t tag,effect;};\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,1,1};oresforge_entry_effect(&o);return o.tag||o.effect!='+effect+'ULL||(!o.effect&&o.value!='+literal+');}\n');
  ok(cc,['-c','guest.s','-o','guest.o']);assert.equal(ok('nm',['-u','guest.o']).trim(),'');
  for(const opt of ['-O0','-O2']){
   ok(cc,['-std=c11','-Wall','-Wextra','-Werror',opt,'driver.c','guest.o','-o','guest']);
   assert.equal(ok(join(dir,'guest'),[]),'');linked++;
  }
 }
 for(const source of negatives){
  writeFileSync(file,source);
  const r=run(compiler,['emit-call-asm','x86_64',file]);
  assert.notEqual(r.status,0);assert.equal(r.stdout,'');assert.ok(r.stderr.trim());
 }
 assert.equal(linked,26);
 console.log('FORGE_NEUTRAL_IDENTITY_NATIVE_PASS cases=13 links=26 rejected=6');
}finally{rmSync(dir,{recursive:true,force:true});}
