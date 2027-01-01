import assert from 'node:assert/strict';
import {mkdtempSync,writeFileSync,rmSync,readFileSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
assert.equal(process.argv.length,3);
const compiler=resolve(process.argv[2]);
const cc=process.env.CC||'cc';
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
      [marker+' 42; return Integer.div_trunc(1, 0);',42],
      [marker+' 0; return 42;',42],
      [marker+' candidate(41); return Integer.div_trunc(1, 0);',42],
      [marker+' candidate(-1); return 42;',42]
    ];
    for(const [body,expected] of cases){
      writeFileSync(join(dir,'guest.atto'),'fnc candidate(int x): int { return x+1; } pub fnc main(): int { '+body+' }');
      const asm=run(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')]);
      assert.ok(asm.trim());
      writeFileSync(join(dir,'guest.s'),asm);
      writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={0,1,1}; oresforge_entry_effect(&o); return o.value!='+(BigInt(expected)===-9223372036854775808n?'INT64_MIN':'('+expected+'LL)')+' || o.tag || o.effect;}\n');
      run(cc,['-c','guest.s','-o','guest.o']);
      assert.equal(run('nm',['-u','guest.o']).trim(),'');
      for(const opt of ['-O0','-O2']){
        run(cc,['-std=c11',opt,'driver.c','guest.o','-o','guest']);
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
    extended.push(['pub fnc main(): int { '+mark+' Integer.div_trunc(1, 0); return 42; }',0,65538]);
    extended.push(['pub fnc main(): int { '+mark+' 0; return Integer.div_trunc(1, 0); }',0,65538]);
  }
  for (const mark of ['^?=', 'return?=']) {
    extended.push(['fnc probe(int x): bool { return x eq 42; } fnc chosen(int x): bool { '+mark+'false probe(x); return true; } pub fnc main(): int { if chosen(0) then return 1; fi return 42; }',42,0]);
    extended.push(['fnc probe(int x): bool { return x eq 42; } fnc chosen(int x): bool { '+mark+'[false,true] probe(x); return true; } pub fnc main(): int { if chosen(0) then return 1; fi return 42; }',42,0]);
    extended.push(['fnc identity(int x): int { return x; } pub fnc main(): int { '+mark+'['+Array.from({length:64},(_,i)=>i).join(',')+'] identity(63); return 1; }',63,0]);
    extended.push(['pub fnc main(): int { '+mark+'0 Integer.div_trunc(1, 0); return 42; }',0,65538]);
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
    extended.push(['fnc candidate(int x): Result<int,Error> { return trap (Integer.div_trunc(42, x)); } pub fnc main(): int { '+mark+' candidate(0); '+mark+' candidate(1); return 1; }',42,0]);
    extended.push(['pub fnc main(): int { '+mark+' Some(Integer.div_trunc(1, 0)); return 42; }',0,65538]);
    extended.push(['pub fnc main(): int { '+mark+' Ok(Integer.div_trunc(1, 0)); return 42; }',0,65538]);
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
    run(cc,['-c','guest.s','-o','guest.o']);
    assert.equal(run('nm',['-u','guest.o']).trim(),'');
    for(const opt of ['-O0','-O2']){
      run(cc,['-std=c11',opt,'driver.c','guest.o','-o','guest']);
      run(join(dir,'guest'),[]); positives++;
    }
  }
  assert.equal(positives,100);assert.equal(negatives,27);
  const raw=readFileSync(new URL('./fixtures/conditional-return-boundaries-v1.json',import.meta.url));
  const blob=createHash('sha1').update(Buffer.from('blob '+raw.length+'\0','ascii')).update(raw).digest('hex');
  assert.equal(blob,'9ddd5f69103409c0155b7fdaf0276c7c3eda0b08');
  const corpus=JSON.parse(raw.toString('utf8'));
  assert.equal(corpus.schemaVersion,1);
  assert.equal(corpus.feature,'conditional-return-v1-boundaries');
  assert.equal(corpus.cases.length,20);
  assert.equal(new Set(corpus.cases.map(x=>x.id)).size,20);
  let canonicalPositive=0,canonicalNegative=0,canonicalLinked=0;
  for(const item of corpus.cases){
    writeFileSync(join(dir,'guest.atto'),item.source);
    const emitted=spawnSync(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')],{cwd:dir,encoding:'utf8',timeout:30000});
    assert.ifError(emitted.error);assert.equal(emitted.signal,null,item.id);
    if(item.expect==='reject'){
      assert.notEqual(emitted.status,0,item.id);
      assert.equal(emitted.stdout,'',item.id);
      assert.ok(emitted.stderr.trim(),item.id);
      canonicalNegative++;continue;
    }
    assert.equal(item.expect,'accept');assert.equal(emitted.status,0,item.id+': '+emitted.stderr);
    assert.ok(emitted.stdout.trim(),item.id);assert.equal(emitted.stderr,'',item.id);
    assert.ok(Number.isSafeInteger(item.expectedReturn));
    assert.equal(run(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')]),emitted.stdout,item.id+' deterministic');
    writeFileSync(join(dir,'guest.s'),emitted.stdout);
    writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,1,1}; oresforge_entry_effect(&o); return o.value!='+item.expectedReturn+'LL || o.tag || o.effect;}\n');
    run(cc,['-c','guest.s','-o','guest.o']);
    assert.equal(run('nm',['-u','guest.o']).trim(),'');
    for(const opt of ['-O0','-O2']){
      run(cc,['-std=c11',opt,'driver.c','guest.o','-o','guest']);
      assert.equal(run(join(dir,'guest'),[]),'',item.id);canonicalLinked++;
    }
    canonicalPositive++;
  }
  assert.equal(canonicalPositive,10);assert.equal(canonicalNegative,10);assert.equal(canonicalLinked,20);
  const settlement=readFileSync(new URL('./fixtures/scoped-settlement-truth-table.atto',import.meta.url));
  assert.equal(createHash('sha1').update(Buffer.from('blob '+settlement.length+'\0','ascii')).update(settlement).digest('hex'),'b0cac57dfd9792659b47748e7d73803f661a2dfb');
  // Preserve the original canonical fixture and explicit monolithic budget denial.
  writeFileSync(join(dir,'guest.atto'),settlement);
  const oversized=spawnSync(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')],{cwd:dir,encoding:'utf8',timeout:30000});
  assert.ifError(oversized.error);assert.equal(oversized.signal,null);
  assert.notEqual(oversized.status,0);assert.equal(oversized.stdout,'');
  assert.match(oversized.stderr,/callable AST node budget exceeded/);
  const original=settlement.toString('utf8');
  const mainStart=original.indexOf('pub fnc main(): int {');
  assert.ok(mainStart>0);
  const prefix=original.slice(0,mainStart);
  const main=original.slice(mainStart+'pub fnc main(): int {'.length);
  const pattern=/if \(settlement\((\d+), (true|false), (true|false), (true|false)\) eq (\d+)\) eq false then\s+return (\d+);\s+fi/g;
  const rows=[...main.matchAll(pattern)];
  assert.equal(rows.length,32);
  assert.equal(main.replace(pattern,'').trim(),'return 42;\n}');
  const keys=new Set();
  for(const [i,row] of rows.entries()){
    const [,request,scope,result,dead,expected,id]=row;
    assert.equal(Number(id),i+1);
    keys.add([request,scope,result,dead].join(','));
    const oracle=scope==='true'?(request==='1'&&result==='true'?1:request==='2'&&dead==='true'?2:0):0;
    assert.equal(Number(expected),oracle);
  }
  assert.equal(keys.size,32);
  let settlementLinks=0,mutationLinks=0;
  function executeSettlement(body,expected,mutation){
    writeFileSync(join(dir,'guest.atto'),prefix+'pub fnc main(): int {\n'+body+'\nreturn 42;\n}\n');
    const asm=run(compiler,['emit-call-asm','x86_64',join(dir,'guest.atto')]);
    assert.ok(asm.trim());
    writeFileSync(join(dir,'guest.s'),asm);
    writeFileSync(join(dir,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,1,1}; oresforge_entry_effect(&o); return o.value!='+expected+' || o.tag || o.effect;}\n');
    run(cc,['-c','guest.s','-o','guest.o']);
    assert.equal(run('nm',['-u','guest.o']).trim(),'');
    for(const opt of ['-O0','-O2']){
      run(cc,['-std=c11',opt,'driver.c','guest.o','-o','guest']);
      assert.equal(run(join(dir,'guest'),[]),'');
      if(mutation)mutationLinks++;else settlementLinks++;
    }
  }
  for(let i=0;i<rows.length;i+=4)
    executeSettlement(rows.slice(i,i+4).map(row=>row[0]).join('\n'),42,false);
  for(const row of rows){
    const expected=Number(row[5]),wrong=(expected+1)%3;
    const changed=row[0].replace(') eq '+expected+') eq false',') eq '+wrong+') eq false');
    assert.notEqual(changed,row[0]);
    executeSettlement(changed,Number(row[6]),true);
  }
  assert.equal(settlementLinks,16);assert.equal(mutationLinks,64);
  console.log('FORGE_SCOPED_SETTLEMENT_NATIVE_PASS cases=32 links='+settlementLinks+' mutation_links='+mutationLinks+' monolithic_denied=1');

  console.log('FORGE_CONDITIONAL_CANONICAL_PASS accepted=10 rejected=10 linked=20 blob='+blob);
  console.log('FORGE_CONDITIONAL_RETURN_PASS native='+positives+' negatives='+negatives);
}finally{rmSync(dir,{recursive:true,force:true});}
