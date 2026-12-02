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
  // Runtime bool, full selector budget and fault-before-fallback.
  const extended = [];
  for (const mark of ['^?', 'return?']) {
    extended.push(['fnc probe(int x): bool { return x eq 42; } fnc chosen(int x): bool { '+mark+' probe(x); return false; } pub fnc main(): int { if chosen(42) then return 42; fi return 1; }',42,0]);
    extended.push(['fnc probe(int x): bool { return x eq 42; } fnc chosen(int x): bool { '+mark+' probe(x); return true; } pub fnc main(): int { if chosen(0) then return 42; fi return 1; }',42,0]);
    extended.push(['pub fnc main(): int { '+mark+' 1 / 0; return 42; }',0,65538]);
    extended.push(['pub fnc main(): int { '+mark+' 0; return 1 / 0; }',0,65538]);
  }
  for (const mark of ['^?=', 'return?=']) {
    extended.push(['fnc probe(int x): bool { return x eq 42; } fnc chosen(int x): bool { '+mark+'false probe(x); return true; } pub fnc main(): int { if chosen(0) then return 1; fi return 42; }',42,0]);
    extended.push(['fnc probe(int x): bool { return x eq 42; } fnc chosen(int x): bool { '+mark+'[false,true] probe(x); return true; } pub fnc main(): int { if chosen(0) then return 1; fi return 42; }',42,0]);
    extended.push(['fnc identity(int x): int { return x; } pub fnc main(): int { '+mark+'['+Array.from({length:64},(_,i)=>i).join(',')+'] identity(63); return 1; }',63,0]);
    extended.push(['pub fnc main(): int { '+mark+'0 1 / 0; return 42; }',0,65538]);
    for (const invalid of [Array.from({length:65},(_,i)=>i).join(','), Array.from({length:64},(_,i)=>i===63?0:i).join(',')]) {
      writeFileSync(join(dir,'guest.atto'),'pub fnc main(): int { '+mark+'['+invalid+'] 63; return 42; }');
      const rejected=spawnSync(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')],{cwd:dir,encoding:'utf8',timeout:30000});
      assert.ifError(rejected.error);assert.equal(rejected.signal,null);assert.notEqual(rejected.status,0);assert.equal(rejected.stdout,'');assert.ok(rejected.stderr.trim()); negatives++;
    }
  }
  for(const mark of ['^?','return?']){
    extended.push(['pub fnc main(): int { '+mark+' Some(0); return 42; }',0,0]);
    extended.push(['pub fnc main(): int { '+mark+' None; '+mark+' Some(42); return 1; }',42,0]);
    extended.push(['pub fnc main(): int { '+mark+' Ok(0); return 42; }',0,0]);
    extended.push(['fnc candidate(int x): Option<int> { return if x eq 0 then None else Some(x) fi; } pub fnc main(): int { '+mark+' candidate(0); '+mark+' candidate(42); return 1; }',42,0]);
    extended.push(['fnc candidate(int x): Result<int,Error> { return trap (42 / x); } pub fnc main(): int { '+mark+' candidate(0); '+mark+' candidate(1); return 1; }',42,0]);
    extended.push(['pub fnc main(): int { '+mark+' Some(1 / 0); return 42; }',0,65538]);
    extended.push(['pub fnc main(): int { '+mark+' Ok(1 / 0); return 42; }',0,65538]);
  }
  for(const mark of ['^?=','return?=']){
    for(const operand of ['Some(0)','None','Ok(0)']){
      writeFileSync(join(dir,'guest.atto'),'pub fnc main(): int { '+mark+'0 '+operand+'; return 42; }');
      const rejected=spawnSync(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')],{cwd:dir,encoding:'utf8',timeout:30000});
      assert.ifError(rejected.error);assert.equal(rejected.signal,null);assert.notEqual(rejected.status,0);assert.equal(rejected.stdout,'');assert.ok(rejected.stderr.trim()); negatives++;
    }
  }
  for(const [source,expected,effect] of extended) {
    writeFileSync(join(dir,'guest.atto'),source);
    const asm=run(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')]);
    assert.ok(asm.trim());
    writeFileSync(join(dir,'guest.s'),asm);
    writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,1,1}; oresforge_entry_effect(&o); return o.effect!='+effect+'ULL || o.tag || ('+effect+'==0 && o.value!='+expected+'LL);}\n');
    run('cc',['-c','guest.s','-o','guest.o']);
    assert.equal(run('nm',['-u','guest.o']).trim(),'');
    for(const opt of ['-O0','-O2']){
      run('cc',['-std=c11',opt,'driver.c','guest.o','-o','guest']);
      run(join(dir,'guest'),[]); positives++;
    }
  }
  assert.equal(positives,100);assert.equal(negatives,27);
  console.log('FORGE_CONDITIONAL_RETURN_PASS native='+positives+' negatives='+negatives);
}finally{rmSync(dir,{recursive:true,force:true});}
