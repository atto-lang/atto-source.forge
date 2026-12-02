import assert from 'node:assert/strict';
import {mkdtempSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
assert.equal(process.argv.length,3);
const compiler=resolve(process.argv[2]);
const dir=mkdtempSync(join(tmpdir(),'forge-conditional-'));
const run=(cmd,args)=>{const r=spawnSync(cmd,args,{cwd:dir,encoding:'utf8',timeout:30000});assert.ifError(r.error);assert.equal(r.status,0,r.stderr);return r.stdout;};
let positives=0, negatives=0;
try {
  for(const marker of ['^?','return?','^?=','return?=']){
    const explicit=marker.endsWith('=');
    const cases=explicit?[
      [marker+'0 42; '+marker+'0 0; return 1;',0],
      [marker+'[1,42] 7; '+marker+'[1,42] 42; return 1;',42],
      [marker+'-9223372036854775808 -9223372036854775808; return 1;',-9223372036854775808n],
      [marker+'[0,42] candidate(41); return 1;',42],
      [marker+'[0,42] candidate(8); return 42;',42]
    ]:[
      [marker+' 0; '+marker+' -42; return 1;',-42],
      [marker+' 42; return 1 / 0;',42],
      [marker+' 0; return 42;',42],
      [marker+' candidate(41); return 1 / 0;',42],
      [marker+' candidate(-1); return 42;',42]
    ];
    for(const [body,expected] of cases){
      writeFileSync(join(dir,'guest.atto'),'fnc candidate(int x): int { return x+1; } pub fnc main(): int { '+body+' }');
      const asm=run(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')]);
      assert.ok(asm.trim());
      writeFileSync(join(dir,'guest.s'),asm);
      writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={0,1,1}; oresforge_entry_effect(&o); return o.value!='+(BigInt(expected)===-9223372036854775808n?'INT64_MIN':'('+expected+'LL)')+' || o.tag || o.effect;}\n');
      run('cc',['-c','guest.s','-o','guest.o']);
      assert.equal(run('nm',['-u','guest.o']).trim(),'');
      for(const opt of ['-O0','-O2']){
        run('cc',['-std=c11',opt,'driver.c','guest.o','-o','guest']);
        run(join(dir,'guest'),[]); positives++;
      }
    }
  }
  for(const body of ['^ ? 42; return 1;', 'return ? 42; return 1;', '^? =42 42; return 1;', '^?=[] 42; return 1;', 'return?=[1,1] 1; return 1;', '^?=[1,true] 1; return 1;', '^?=[1,] 1; return 1;', '^? true; return 1;', '^?=true 1; return 1;', '^? 0;', '^?;',  'return?=42 false; return 1;', 'return ^? 42;', 'return return?();', 'return return?=();']){
    writeFileSync(join(dir,'guest.atto'),'pub fnc main(): int { '+body+' }');
    const r=spawnSync(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')],{cwd:dir,encoding:'utf8',timeout:30000});
    assert.ifError(r.error);assert.equal(r.signal,null);assert.notEqual(r.status,0,body);assert.equal(r.stdout,'',body);assert.ok(r.stderr.trim()); negatives++;
  }
  for (const name of ['return?', 'return?=']) {
    writeFileSync(join(dir,'guest.atto'),'fnc '+name+'(): int { return 42; } pub fnc main(): int { return 42; }');
    const r=spawnSync(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')],{cwd:dir,encoding:'utf8',timeout:30000});
    assert.ifError(r.error);assert.equal(r.signal,null);assert.notEqual(r.status,0,name);
    assert.equal(r.stdout,'',name);assert.ok(r.stderr.trim()); negatives++;
  }
  assert.equal(positives,40);assert.equal(negatives,17);
  console.log('FORGE_CONDITIONAL_RETURN_PASS native='+positives+' negatives='+negatives);
}finally{rmSync(dir,{recursive:true,force:true});}
