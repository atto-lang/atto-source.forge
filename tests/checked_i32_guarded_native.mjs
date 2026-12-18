import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {createHash} from 'node:crypto';
import {spawnSync} from 'node:child_process';
const raw=readFileSync(new URL('./fixtures/checked-i32-guarded-guest-v1.json',import.meta.url));
assert.equal(createHash('sha1').update('blob '+raw.length+'\0').update(raw).digest('hex'),'feb5b7b3ddeb226af4a96005c87be33821390470');
const f=JSON.parse(raw),compiler=resolve(process.argv[2]),cc=process.argv[3]||'cc';
const dir=mkdtempSync(join(tmpdir(),'forge-i32-'));
const src=join(dir,'guest.atto'),asm=join(dir,'guest.s'),driver=join(dir,'driver.c'),exe=join(dir,'guest');
writeFileSync(driver,'#include <stdint.h>\n#include <inttypes.h>\n#include <stdlib.h>\n#include <stdio.h>\nextern int32_t atto_i32_entry(int32_t);\nint main(int argc,char**argv){if(argc!=2)return 2;printf("%" PRId32 "\\n",atto_i32_entry((int32_t)strtoll(argv[1],0,10)));return 0;}\n');
const run=(bin,args)=>{const r=spawnSync(bin,args,{encoding:'utf8',timeout:20000,maxBuffer:1024*1024});assert.ifError(r.error);return r;};
function emit(source,mode){writeFileSync(src,source);return run(compiler,[mode?'emit-static-checked-i32-asm-v1':'emit-checked-i32-asm-v1','x86_64',src]);}
function build(source,mode){const r=emit(source,mode);assert.equal(r.status,0,r.stderr);assert.equal(r.signal,null);assert.match(r.stdout,/atto_i32_entry:/);writeFileSync(asm,r.stdout);const link=run(cc,['-std=c11','-O2','-Wall','-Wextra','-Werror',driver,asm,'-o',exe]);assert.equal(link.status,0,link.stderr);}
try{
let values=0,traps=0,denials=0;
for(const c of f.positive)for(const mode of [false,true]){build(c.source,mode);for(let i=0;i<f.vectors.length;i++){const r=run(exe,[String(f.vectors[i])]);assert.equal(r.status,0,c.id);assert.equal(r.stdout.trim(),String(c.expected[i]),c.id);values++;}}
for(const c of f.negative){build(c.source,false);const r=run(exe,[String(c.overflowWitness)]);assert.equal(r.signal,'SIGILL',c.id);traps++;const d=emit(c.source,true);assert.equal(d.status,1,c.id);assert.equal(d.stdout,'');assert.match(d.stderr,/E_CHECKED_I32_UNPROVEN/);denials++;}
assert.deepEqual([values,traps,denials],[180,8,8]);
for(const source of ['pub fnc main(int x): i32 { return x; }','pub fnc main(i32 x): i32 { return missing; }','pub fnc main(i32 x): i32 { const i32 x = 1; return x; }','pub fnc main(i32 x): i32 { return 2147483648; }','pub fnc main(i32 x): i32 { return '+ '('.repeat(34)+'x'+')'.repeat(34)+'; }'])for(const mode of [false,true]){const d=emit(source,mode);assert.equal(d.status,1);assert.equal(d.stdout,'');assert.match(d.stderr,/E_CHECKED_I32_SOURCE/);}
console.log('FORGE_GUARDED_I32_PASS values=180 traps=8 static_denials=8 source_denials=10');
}finally{rmSync(dir,{recursive:true,force:true});}
