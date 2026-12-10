import assert from 'node:assert/strict';
import {mkdtempSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
assert.equal(process.argv.length,3);
const compiler=resolve(process.argv[2]),cc=process.env.CC||'cc';
const dir=mkdtempSync(join(tmpdir(),'forge-vision-'));
const run=(cmd,args)=>{const r=spawnSync(cmd,args,{cwd:dir,encoding:'utf8',timeout:30000,maxBuffer:4*1024*1024});assert.ifError(r.error);assert.equal(r.signal,null);assert.equal(r.status,0,r.stderr);return r.stdout;};
const budget=(u,n,b)=>b>0n&&b<=2147483647n&&u>=0n&&n>0n&&u+n<=b;
const overlap=(a,b,i,t)=>a>0n&&a<=4194304n&&b>0n&&b<=4194304n&&i>=0n&&i<=a&&i<=b&&t>=0n&&t<=100n&&i*100n>(a+b-i)*t;
const bv=[[0,1,1],[1,1,1],[-1,1,1],[0,0,1],[2147483646,1,2147483647],[2147483646,2,2147483647],[0,1,2147483648],[0,1,0]].map(x=>x.map(BigInt));
const iv=[[1,1,1,100],[1,1,1,50],[1,1,0,0],[4194304,4194304,4194304,100],[4194304,4194304,4194304,50],[4194305,1,1,50],[1,1,2,0],[1,1,1,101]].map(x=>x.map(BigInt));
const helpers={budget:'fnc budget(int u,int n,int b): int { if b < 1 then return 0; fi if b > 2147483647 then return 0; fi if u < 0 then return 0; fi if u > b then return 0; fi if n < 1 then return 0; fi if n <= b-u then return 1; fi return 0; }',
overlap:'fnc overlap(int a,int b,int i,int t): int { if a < 1 then return 0; fi if a > 4194304 then return 0; fi if b < 1 then return 0; fi if b > 4194304 then return 0; fi if i < 0 then return 0; fi if i > a then return 0; fi if i > b then return 0; fi if t < 0 then return 0; fi if t > 100 then return 0; fi if i*100 > (a+b-i)*t then return 1; fi return 0; }'};
let cases=0,links=0;
function execute(name,inputs,expected){
 const source=helpers[name]+'\npub fnc main(): int { return '+name+'('+inputs.join(',')+'); }';
 writeFileSync(join(dir,'guest.atto'),source);
 const asm=run(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')]);assert.ok(asm.trim());
 writeFileSync(join(dir,'guest.s'),asm);
 run(cc,['-c','guest.s','-o','guest.o']);assert.equal(run('nm',['-u','guest.o']).trim(),'');
 for(const opt of ['-O0','-O2']){
  writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,1,1}; oresforge_entry_effect(&o); return o.value!='+expected+'LL || o.tag || o.effect;}\n');
  run(cc,['-std=c11','-Wall','-Wextra','-Werror',opt,'driver.c','guest.o','-o','guest']);run(join(dir,'guest'),[]);links++;
 }
 cases++;
}
try{for(const [name,rows,oracle] of [['budget',bv,budget],['overlap',iv,overlap]])for(const row of rows)execute(name,row,Number(oracle(...row)));
 // A wrong expected result must be detected by the actual linked binary.
 writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,1,1}; oresforge_entry_effect(&o); return o.value!=1 || o.tag || o.effect;}\n');
 run(cc,['-std=c11','driver.c','guest.o','-o','wrong']);const bad=spawnSync(join(dir,'wrong'),[],{cwd:dir,timeout:30000});assert.ifError(bad.error);assert.equal(bad.signal,null);assert.equal(bad.status,1);
 assert.equal(cases,16);assert.equal(links,32);console.log('FORGE_VISION_NATIVE_PASS cases=16 links=32 wrong_oracle=1');
}finally{rmSync(dir,{recursive:true,force:true});}
