import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {mkdtempSync,readFileSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
const bytes=readFileSync(new URL('./fixtures/research-lazy-division-corpus-v1.json',import.meta.url));
assert.equal(createHash('sha1').update('blob '+bytes.length+'\0').update(bytes).digest('hex'),'327ce5e87e0dfee41702c7595cf422ecccd1ba40');
const corpus=JSON.parse(bytes);
assert.equal(corpus.cases.length,72);
const dir=mkdtempSync(join(tmpdir(),'atto-lazy-division-'));
const invoke=(cmd,args)=>{const r=spawnSync(cmd,args,{cwd:dir,encoding:'utf8',timeout:60000,maxBuffer:8*1024*1024});assert.ifError(r.error);return r;};
const run=(cmd,args)=>{const r=invoke(cmd,args);assert.equal(r.signal,null);assert.equal(r.status,0,r.stderr);return r.stdout;};
// Adapt only the zero-argument entry to accept the corpus inputs.
// Preserve the canonical choose function and use the typed native-call compiler.
try {
 assert.equal(process.argv.length,3,'supply actual compiler path');
 const compiler=resolve(process.argv[2]);
 const wrapper='pub fnc main(): int { return 0; }';
 assert.equal(corpus.source.split(wrapper).length,2);
 const source=corpus.source.replace(wrapper,'pub fnc main(int flag, int a, int b): int { return choose(flag, a, b); }');
 const src=join(dir,'guest.atto'),artifact=join(dir,'guest.s'),host=join(dir,'observer.c');
 writeFileSync(src,source);
 const emitted=invoke(compiler,['emit-call-asm','x86_64',src]);
 assert.equal(emitted.signal,null);assert.equal(emitted.status,0,emitted.stderr);
 assert.ok(emitted.stdout.length);assert.equal(emitted.stderr,'');
 assert.match(emitted.stdout,/\.globl oresforge_entry_effect\n/);
 assert.match(emitted.stdout,/call \.Lores_fn_/);
 writeFileSync(artifact,emitted.stdout);
 writeFileSync(host,`#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
struct outcome { int64_t value; uint64_t tag; uint64_t effect; };
extern void oresforge_entry_effect(struct outcome*, int64_t,int64_t,int64_t);
int main(int argc,char **argv){
 if(argc!=4)return 65;
 int64_t v[3];
 for(int i=0;i<3;i++){char *end=0;errno=0;v[i]=strtoimax(argv[i+1],&end,10);if(errno||!*argv[i+1]||*end)return 66;}
 struct outcome result={-1,UINT64_MAX,UINT64_MAX};
 oresforge_entry_effect(&result,v[0],v[1],v[2]);
 for(int i=0;i<8;i++){struct outcome again={-1,UINT64_MAX,UINT64_MAX};oresforge_entry_effect(&again,v[0],v[1],v[2]);if(result.value!=again.value||result.tag!=again.tag||result.effect!=again.effect)return 67;}
 return printf("%" PRId64 " %" PRIu64 " %" PRIu64 "\\n",result.value,result.tag,result.effect)<0?68:0;
}
`);
 const faultCodes={integer_overflow:65537,division_by_zero:65538};
 for(const opt of ['-O0','-O2']){
  const exe=join(dir,'guest'+opt);
  run('cc',['-std=c11','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all',opt,host,artifact,'-o',exe]);
  let values=0,faults=0;
  for(const c of corpus.cases){
   const res=invoke(exe,[c.flag,c.a,c.b]);
   assert.equal(res.signal,null);assert.equal(res.status,0,res.stderr);assert.equal(res.stderr,'');
   if(c.fault){assert.ok(Object.hasOwn(faultCodes,c.fault));assert.equal(res.stdout,'0 0 '+faultCodes[c.fault]+'\n');faults++;}
   else{assert.equal(res.stdout,c.expected+' 0 0\n');values++;}
  }
  assert.equal(values,65);assert.equal(faults,7);
 }
 console.log('ADAPTED_GUEST values=130 typed_faults=14; canonical choose body retained; entry signature adapted');
}finally{rmSync(dir,{recursive:true,force:true});}
