// Explicit compiler-owned closed-profile assembly mode. No test rewriting.
import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
import {createHash} from 'node:crypto';
const [compilerArg,fixturesArg,carrierArg,includeArg]=process.argv.slice(2);
assert.ok(compilerArg&&fixturesArg&&carrierArg&&includeArg);
const compiler=resolve(compilerArg),root=resolve(fixturesArg),carrier=resolve(carrierArg),include=resolve(includeArg);
const manifest=JSON.parse(readFileSync(join(root,'manifest.json'),'utf8'));
assert.equal(manifest.cases.length,12);
const dir=mkdtempSync(join(tmpdir(),'atto-guest-heap32-'));
const run=(cmd,args)=>{const r=spawnSync(cmd,args,{encoding:'utf8',timeout:60000,maxBuffer:1048576});assert.ifError(r.error);assert.equal(r.signal,null);return r;};
const ok=(cmd,args)=>{const r=run(cmd,args);assert.equal(r.status,0,cmd+': '+r.stderr);return r;};
const sha=b=>createHash('sha256').update(b).digest('hex');
const inputs=[...Array.from({length:41},(_,i)=>BigInt(i-20)),-9223372036854775808n,-4294967296n,-2147483649n,-256n,255n,256n,2147483648n,4294967296n,9223372036854775807n];
function expected(id,i){
 if(id==='array-write-frame'&&i>=0n&&i<3n){const a=[11,22,33];a[Number(i)]=42;return {status:0,stdout:[a[0],42,a[2]].join('\n')+'\n'};}
 if(id==='tuple-dynamic-read'&&i>=0n&&i<2n)return {status:0,stdout:[11,42][Number(i)]+'\n'};
 return {status:10,stdout:''};
}
let closed=0,external=0,exhaustion=0,admission=0;
try{
 for(const c of manifest.cases){
  assert.match(c.id,/^[a-z0-9-]+$/);assert.equal(c.path,c.id+'.atto');
  const file=join(root,c.path),bytes=readFileSync(file);
  assert.equal(createHash('sha1').update('blob '+bytes.length+'\0').update(bytes).digest('hex'),c.blob);
  const original=ok(compiler,['emit-sequence-asm','x86_64',file]).stdout;
  const heap=ok(compiler,['emit-sequence-heap32-asm-v1','x86_64',file]).stdout;
  assert.ok(!original.includes('atto_sequence_heap32'));
  assert.ok(heap.includes('atto_sequence_heap32_acquire@PLT'));
  assert.equal(heap.split('call atto_sequence_heap32_release@PLT').length,3);
  if(c.id==='array-write-frame'){
   const bad=run(compiler,['emit-sequence-heap32-asm-v1','aarch64',file]);
   assert.notEqual(bad.status,0);assert.equal(bad.stdout,'');admission++;
  }
  const sel=original.match(/\.Lseq_selector:\n  movabsq \$(-?\d+), %rax\n  ret\n/);assert.ok(sel);
  for(const opt of ['-O0','-O2']){
   for(const [mode,ir] of [['stack',original],['heap32',heap]]){
    const p=join(dir,c.id+'-'+mode+opt),ll=p+'.s',obj=p+'.o',exe=p+'.elf';writeFileSync(ll,ir);
    ok('clang',[opt,'-c',ll,'-o',obj]);
    ok('objcopy',['--redefine-sym','main=atto_fixture_closed_main',obj]);
    ok('clang++',['-std=c++17',opt,'-I'+include,carrier,obj,'-o',exe]);
    assert.equal(readFileSync(exe).subarray(0,4).toString('hex'),'7f454c46');
    const g=run(exe,[sel[1]]);assert.equal(g.stderr,'');
    if(c.expected.kind==='stdout'){assert.equal(g.status,0);assert.equal(g.stdout,c.expected.value);}
    else{assert.equal(g.status,10);assert.equal(g.stdout,c.expected.stdoutBeforeFailure);}
    closed++;
    if(mode==='heap32'){const e=run(exe,[sel[1],'exhausted']);assert.equal(e.status,12);assert.equal(e.stdout,'');assert.equal(e.stderr,'');exhaustion++;}
    if(c.expected.kind==='stdout')for(const i of inputs){const g=run(exe,[String(i)]),want=expected(c.id,i);assert.equal(g.stderr,'');assert.deepEqual({status:g.status,stdout:g.stdout},want);external++;}
    console.log(JSON.stringify({id:c.id,mode,opt,elf_sha256:sha(readFileSync(exe)),status:g.status}));
   }
  }
 }
 const ordinary=join(dir,'ordinary.atto');writeFileSync(ordinary,'pub fnc main(): int { return 0; }');
 const denied=run(compiler,['emit-sequence-heap32-asm-v1','x86_64',ordinary]);assert.notEqual(denied.status,0);assert.equal(denied.stdout,'');admission++;
 assert.deepEqual([closed,external,exhaustion,admission],[48,400,24,2]);
 console.log('FORGE_DIRECT_HEAP32_ASM_PASS closed=48 external=400 exhaustion=24 admission=2');
}finally{rmSync(dir,{recursive:true,force:true});}
