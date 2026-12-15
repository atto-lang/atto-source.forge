import assert from 'node:assert/strict';
import {mkdtempSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
assert(process.env.ATTO_COMPILER);
const compiler=resolve(process.env.ATTO_COMPILER);
const dir=mkdtempSync(join(tmpdir(),'atto-forge-mul-'));
const run=(cmd,args)=>{const r=spawnSync(cmd,args,{cwd:dir,encoding:'utf8',timeout:30000});if(r.error)throw r.error;return r;};
const lo=-(1n<<63n),hi=(1n<<63n)-1n,fit=v=>v>=lo&&v<=hi;
const edge=[lo,-1n,0n,1n,2n,hi];
try{
 const c=join(dir,'observer.c');
 writeFileSync(c,'#include <stdint.h>\n#include <inttypes.h>\n#include <stdio.h>\n#include <stdlib.h>\nextern int64_t oresforge_entry(int64_t,int64_t,int64_t);\nint main(int argc,char**argv){if(argc!=4)return 65;printf("%" PRId64 "\\n",oresforge_entry(strtoimax(argv[1],0,10),strtoimax(argv[2],0,10),strtoimax(argv[3],0,10)));return 0;}\n');
 let returns=0,traps=0,distinct=0;
 for(const [side,expr] of [['left','(a*b)*c'],['right','a*(b*c)']]){
  const source=join(dir,side+'.atto'),asm=join(dir,side+'.s'),exe=join(dir,side);
  writeFileSync(source,'pub fnc main(a:int,b:int,c:int):int{return '+expr+';}\n');
  const compiled=run(compiler,['emit-runtime-asm','x86_64',source]);assert.equal(compiled.status,0,compiled.stderr);
  assert.match(compiled.stdout,/imulq/);assert.match(compiled.stdout,/jo \.Loresforge_overflow/);
  writeFileSync(asm,compiled.stdout);
  const linked=run('cc',['-O2','-Wall','-Wextra','-Werror',c,asm,'-o',exe]);assert.equal(linked.status,0,linked.stderr);
  for(const a of edge)for(const b of edge)for(const c of edge){
   const total=a*b*c,l=fit(a*b)&&fit(total),r=fit(b*c)&&fit(total);
   if(side==='left'&&l!==r)distinct++;
   const out=run(exe,[String(a),String(b),String(c)]);
   if(side==='left'?l:r){assert.equal(out.status,0);assert.equal(out.stdout,String(total)+'\n');assert.equal(out.stderr,'');returns++;}
   else{assert.equal(out.signal,'SIGILL');assert.equal(out.stdout,'');assert.equal(out.stderr,'');traps++;}
  }
 }
 assert.equal(returns+traps,432);assert(returns>0&&traps>0&&distinct>0);
 console.log('FORGE_MUL_ASM_PASS cases=432 returns='+returns+' traps='+traps+' distinct='+distinct);
}finally{rmSync(dir,{recursive:true,force:true});}
