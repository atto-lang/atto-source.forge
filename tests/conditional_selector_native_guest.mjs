import assert from 'node:assert/strict';
import {mkdtempSync,writeFileSync,rmSync,readFileSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {selectorCases} from './fixtures/conditional-return-selector-corpus.mjs';
assert.equal(process.argv.length,3);
const raw=readFileSync(new URL('./fixtures/conditional-return-selector-corpus.mjs',import.meta.url));
assert.equal(createHash('sha1').update(Buffer.from('blob '+raw.length+'\0','ascii')).update(raw).digest('hex'),'f65c58970c2e23335c03660e8fe96a0bf2b94b58');
const cases=selectorCases();
assert.equal(cases.length,318);
assert.equal(new Set(cases.map(c=>c.id)).size,318);
const compiler=resolve(process.argv[2]);
const dir=mkdtempSync(join(tmpdir(),'forge-selector-'));
const invoke=(cmd,args)=>{const r=spawnSync(cmd,args,{cwd:dir,encoding:'utf8',timeout:30000,maxBuffer:4*1024*1024});assert.ifError(r.error);assert.equal(r.signal,null);return r;};
const run=(cmd,args)=>{const r=invoke(cmd,args);assert.equal(r.status,0,r.stderr);return r.stdout;};
const input=join(dir,'guest.atto');
let positives=0, negatives=0;
function execute(source,expected,id){
  writeFileSync(input,source);
  const asm=run(compiler,['emit-call-asm','x86_64',input]);
  assert.ok(asm.trim(),id);
  writeFileSync(join(dir,'guest.s'),asm);
  const value=BigInt(expected);
  const literal=value===-(1n<<63n)?'INT64_MIN':'('+value.toString()+'LL)';
  writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={0,1,1}; oresforge_entry_effect(&o); return o.value!='+literal+' || o.tag || o.effect;}\n');
  run('cc',['-c','guest.s','-o','guest.o']);
  assert.equal(run('nm',['-u','guest.o']).trim(),'',id+' unresolved imports');
  run('cc',['-std=c11','-O2','driver.c','guest.o','-o','guest']);
  run(join(dir,'guest'),[]);
}
try {
  for(const c of cases){
    if(c.expect==='reject'){
      writeFileSync(input,c.source);
      const r=invoke(compiler,['emit-call-asm','x86_64',input]);
      assert.notEqual(r.status,0,c.id);
      assert.equal(r.stdout,'',c.id);
      assert.ok(r.stderr.trim(),c.id+' missing diagnostic');
      execute('pub fnc main(): int { return? 42; return 1; }','42',c.id+' recovery');
      negatives++;
    } else {
      assert.equal(c.expect,'accept');
      execute(c.source,c.expectedReturn,c.id);
      positives++;
    }
  }
  assert.equal(positives,314);assert.equal(negatives,4);
  console.log('FORGE_SHARED_SELECTOR_PASS native='+positives+' negatives='+negatives);
} finally {rmSync(dir,{recursive:true,force:true});}
