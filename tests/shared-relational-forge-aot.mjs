import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {mkdtempSync,readFileSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
assert.equal(process.argv.length,3);
const compiler=resolve(process.argv[2]),cc=process.env.CC||'cc';
const pins={
  "stdlib/core/query_bounds.atto": "63d1c659e49967777fc6ff0240699d4c6fabf578",
  "conformance/relational/query_bounds.atto": "2b65b253e6ab249231bde83584d955d17818a961",
  "stdlib/core/query_truth.atto": "f9259c61f9197140144c6b56bd97613ff06ae1af",
  "conformance/relational/query_truth.atto": "5c740cb9201571ee90139c2a7967cb8ff58208f0",
  "stdlib/core/query_range.atto": "fc7ba6d56993570295563d22d3ba428ed8447146",
  "conformance/relational/query_range.atto": "ce2d82cb1bf6a278bcf83b364215f7705983bb43",
  "stdlib/core/query_key.atto": "9598b3416812fba835632dc1bc9f01e4437d48c1",
  "conformance/relational/query_key.atto": "d46d09c9c6a0a74b3e83282f3c385edf9b11973c",
  "stdlib/core/query_index.atto": "b56cb7b9ec0e2119945c73fcecbcff352635cc52",
  "conformance/relational/query_index.atto": "d3afbd24266f7511578893dbc9382b6e7b61b6f7"
};
const cases=[["query_bounds","query"],["query_truth","truth"],["query_range","ranges"],["query_key","keys"],["query_index","index"]];
function load(path){
 const b=readFileSync(new URL('./fixtures/shared-relational-v1/'+path,import.meta.url));
 assert.equal(createHash('sha1').update(Buffer.from('blob '+b.length+'\0','ascii')).update(b).digest('hex'),pins[path],path);
 return new TextDecoder('utf-8',{fatal:true}).decode(b);
}
const dir=mkdtempSync(join(tmpdir(),'forge-relational-'));
function run(cmd,args){
 const r=spawnSync(cmd,args,{cwd:dir,encoding:'utf8',timeout:30000});
 assert.ifError(r.error);assert.equal(r.signal,null);assert.equal(r.status,0,r.stderr);
 return r.stdout;
}
let positive=0,negative=0;
try{
 for(const [name,alias] of cases){
  const path='stdlib/core/'+name+'.atto',core=load(path),entry=load('conformance/relational/'+name+'.atto');
  const header='import module '+alias+' from "'+path+'";\n';
  assert.ok(entry.startsWith(header));const body=entry.slice(header.length);
  assert.ok(body.includes(alias+'.')&&!body.includes('import'));
  const src=join(dir,'guest.atto');
  // Explicit test-only flattening. Preserve canonical arrow syntax.
  writeFileSync(src,core+'\n'+body.replaceAll(alias+'.',''));
  const asm=run(compiler,['emit-call-asm','x86_64',src]);assert.ok(asm.trim());
  writeFileSync(join(dir,'guest.s'),asm);
  writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,1,1};oresforge_entry_effect(&o);return o.value!=0 || o.tag!=0 || o.effect!=0;}\n');
  run(cc,['-c','guest.s','-o','guest.o']);
  assert.equal(run('nm',['-u','guest.o']).trim(),'','unexpected undefined guest symbols');
  for(const opt of ['-O0','-O2']){
   run(cc,['-std=c11',opt,'-Wall','-Wextra','-Werror','driver.c','guest.o','-o','guest']);
   run(join(dir,'guest'),[]);positive++;
   console.log('RELATIONAL_FORGE_NATIVE_PASS '+name+' '+cc+' '+opt);
  }
 }
 for(const call of ['query_row_valid(true,0)','query_row_valid(0)']){
  const src=join(dir,'bad.atto');
  writeFileSync(src,load('stdlib/core/query_bounds.atto')+'\npub fnc main() -> int { if '+call+' then return 1; fi return 0; }');
  const r=spawnSync(compiler,['emit-call-asm','x86_64',src],{cwd:dir,encoding:'utf8',timeout:30000});
  assert.ifError(r.error);assert.equal(r.signal,null);assert.ok(r.status>0);assert.equal(r.stdout,'');assert.ok(r.stderr.trim());negative++;
 }
 assert.equal(positive,10);assert.equal(negative,2);
 console.log('RELATIONAL_FORGE_NATIVE_PASS positive=10 negative=2');
}finally{rmSync(dir,{recursive:true,force:true});}
