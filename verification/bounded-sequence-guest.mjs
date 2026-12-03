// Actual Forge -> x86-64 assembly -> ELF, external-input harness.
import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
import {createHash} from 'node:crypto';
const [compilerArg,fixtureArg,cc]=process.argv.slice(2);
assert.ok(compilerArg&&fixtureArg&&cc);
const compiler=resolve(compilerArg),root=resolve(fixtureArg);
const manifest=JSON.parse(readFileSync(join(root,'manifest.json'),'utf8'));
assert.equal(manifest.cases.length,12);
const dir=mkdtempSync(join(tmpdir(),'atto-forge-sequence-'));
const run=(cmd,args)=>{
  const r=spawnSync(cmd,args,{encoding:'utf8',timeout:60000,maxBuffer:1024*1024});
  assert.ifError(r.error);assert.equal(r.signal,null,cmd);return r;
};
const ok=(cmd,args)=>{const r=run(cmd,args);assert.equal(r.status,0,cmd+': '+r.stderr);return r;};
const driver=join(dir,'driver.c');
writeFileSync(driver,'#include <errno.h>\n#include <stdint.h>\n#include <stdlib.h>\nextern int atto_sequence_run(int64_t);\nint main(int argc,char**argv){if(argc!=2)return 99;char*end=0;errno=0;long long x=strtoll(argv[1],&end,10);if(errno||end==argv[1]||*end)return 99;return atto_sequence_run((int64_t)x);}\n');
const inputs=[...Array.from({length:41},(_,i)=>BigInt(i-20)),-9223372036854775808n,-4294967296n,-2147483649n,-256n,255n,256n,2147483648n,4294967296n,9223372036854775807n];
let positive=0,negative=0,accepted=0,rejected=0;
try{
  for(const c of manifest.cases){
    assert.match(c.id,/^[a-z0-9-]+$/);assert.equal(c.path,c.id+'.atto');
    const file=join(root,c.path),bytes=readFileSync(file);
    assert.equal(createHash('sha1').update('blob '+bytes.length+'\0').update(bytes).digest('hex'),c.blob);
    const asm=ok(compiler,['emit-sequence-asm','x86_64',file]).stdout;
    assert.match(asm,/cmpq \$0, %rax\n  jl .Lseq_denied/);
    assert.match(asm,/cmpq \$[0-9]+, %rax\n  jge .Lseq_denied/);
    assert.doesNotMatch(asm,/\bcall\s+(?:malloc|calloc|realloc|free|mmap)\b/);
    const path=join(dir,c.id+'.s'),exe=join(dir,c.id),obj=join(dir,c.id+'.o');
    writeFileSync(path,asm);ok(cc,[path,'-o',exe]);
    const elf=readFileSync(exe);assert.equal(elf.subarray(0,4).toString('hex'),'7f454c46');
    const g=run(exe,[]);assert.equal(g.stderr,'');
    if(c.expected.kind==='stdout'){assert.equal(g.status,0);assert.equal(g.stdout,c.expected.value);positive++;}
    else{assert.equal(g.status,10);assert.equal(g.stdout,c.expected.stdoutBeforeFailure);negative++;}
    console.log(JSON.stringify({id:c.id,elf_sha256:createHash('sha256').update(elf).digest('hex'),stdout:g.stdout,status:g.status}));
    if(c.expected.kind==='stdout'){
      ok(cc,['-c',path,'-o',obj]);ok('objcopy',['--redefine-sym','main=atto_fixture_closed_main',obj]);
      const harness=join(dir,c.id+'-external');ok(cc,[driver,obj,'-o',harness]);
      for(const input of inputs){
        const r=run(harness,[String(input)]);assert.equal(r.stderr,'');
        let expected=null;
        if(c.id==='array-write-frame'&&input>=0n&&input<3n){
          const cells=[11,22,33];cells[Number(input)]=42;expected=[cells[0],42,cells[2]].join('\n')+'\n';
        }
        if(c.id==='tuple-dynamic-read'&&input>=0n&&input<2n)expected=[11,42][Number(input)]+'\n';
        if(expected===null){assert.equal(r.status,10);assert.equal(r.stdout,'');rejected++;}
        else{assert.equal(r.status,0);assert.equal(r.stdout,expected);accepted++;}
      }
    }
  }
  const controlSource=readFileSync(join(root,'array-write-frame.atto'),'utf8');
  assert.ok(controlSource.startsWith('fnc '));
  for(const [name,separator] of [['vertical-tab','\x0b'],['form-feed','\x0c']]){
    const path=join(dir,name+'.atto');
    writeFileSync(path,controlSource.replace('fnc ','fnc'+separator));
    const denied=run(compiler,['emit-sequence-asm','x86_64',path]);
    assert.notEqual(denied.status,0,name);
    assert.equal(denied.stdout,'',name);
    assert.match(denied.stderr,/E_UNSUPPORTED/,name);
  }
  assert.deepEqual([positive,negative,accepted,rejected],[2,10,5,95]);
  console.log('FORGE_SEQUENCE_NATIVE_PASS closed=12 external=100 positive=2 negative=10 accepted=5 rejected=95');
}finally{rmSync(dir,{recursive:true,force:true});}
