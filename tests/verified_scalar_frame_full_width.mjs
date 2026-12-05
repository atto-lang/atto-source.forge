// Real generated C++ frame profile, full-width shared corpus, no evaluator fallback.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {mkdtempSync,writeFileSync,readFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {pathToFileURL} from 'node:url';
const [compilerArg,corpusArg,cxx,profile,...extra]=process.argv.slice(2);
assert.ok(compilerArg&&corpusArg&&cxx&&['direct-angle','direct-bullet'].includes(profile)&&!extra.length);
const {nestedCases,sourceFor}=await import(pathToFileURL(resolve(corpusArg)));
const compiler=resolve(compilerArg),work=mkdtempSync(join(tmpdir(),'atto-forge-frame-'));
const src=join(work,'guest.atto'),cpp=join(work,'guest.cpp'),old=join(work,'old.cpp'),exe=join(work,'guest');
function run(cmd,args){
 const x=spawnSync(cmd,args,{encoding:'utf8',timeout:30000,maxBuffer:8*1024*1024});
 assert.ifError(x.error);assert.equal(x.signal,null);return x;
}
function ok(cmd,args){const x=run(cmd,args);assert.equal(x.status,0,x.stderr);return x.stdout;}
let cases=0,values=0,traps=0,invocations=0,reused=0,maxSlots=0;
try{
 for(const row of nestedCases()){
  try{
   writeFileSync(src,sourceFor(row,profile));
   ok(compiler,['--verified-frame-v1',src,'-o',cpp]);
   const emitted=readFileSync(cpp,'utf8');
   ok(compiler,['--verified-frame-v1',src,'-o',cpp]);
   assert.equal(readFileSync(cpp,'utf8'),emitted,'deterministic emission');
   ok(compiler,[src,'-o',cpp]);
   assert.equal(readFileSync(cpp,'utf8'),emitted,'default matches verified profile');
   ok(compiler,['--no-verified-frame-v1',src,'-o',old]);
   const oldCount=[...readFileSync(old,'utf8').matchAll(/ (v[0-9]+)(?:\{| =)/g)].length;
   const match=emitted.match(/alignas\(8\) atto::forge::i64 frame\[([0-9]+)\]\{\}/);
   assert.ok(match&&oldCount>0);
   const slots=Number(match[1]);assert.ok(slots>0&&slots<=oldCount&&slots<=32);
   for(const m of emitted.matchAll(/frame\[([0-9]+)\]/g)){
    if(m.index===match.index+'alignas(8) atto::forge::i64 '.length)continue;
    assert.ok(Number(m[1])<slots,'out of range emitted reference');
   }
   if(slots<oldCount)reused++;maxSlots=Math.max(maxSlots,slots);
   ok(cxx,['-std=c++20','-O2','-I','include',cpp,'-o',exe]);
   for(let i=0;i<2;i++){
    const x=run(exe,[]);
    if(row.expected.outcome==='trap'){assert.equal(x.status,70);assert.equal(x.stderr,'E_OVERFLOW\n');assert.equal(x.stdout,'');}
    else{assert.equal(x.status,0);assert.equal(x.stderr,'');assert.equal(x.stdout,row.expected.value+'\n');}
    invocations++;
   }
   cases++;if(row.expected.outcome==='trap')traps++;else values++;
  }catch(e){throw Error('frame case '+row.id+' '+profile,{cause:e});}
 }
 assert.deepEqual({cases,values,traps,invocations},{cases:1452,values:811,traps:641,invocations:2904});
 assert.ok(reused>0);
 console.log(JSON.stringify({profile,cases,values,traps,invocations,reused,maxSlots}));
}finally{rmSync(work,{recursive:true,force:true});}
