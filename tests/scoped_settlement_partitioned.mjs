// Bounded qualification of all canonical settlement rows; NOT monolithic source parity.
import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync,rmSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
assert.equal(process.argv.length,3);
const compiler=resolve(process.argv[2]);
const raw=readFileSync(new URL('./fixtures/scoped-settlement-truth-table.atto',import.meta.url));
assert.equal(createHash('sha1').update('blob '+raw.length+'\0').update(raw).digest('hex'),'b0cac57dfd9792659b47748e7d73803f661a2dfb');
const source=raw.toString('utf8');
const split=source.split('pub fnc main(): int {');
assert.equal(split.length,2);
const helper=split[0];
const rowRE=/  if \(settlement\(([0-3]), (false|true), (false|true), (false|true)\) eq ([0-2])\) eq false then\n    return ([1-9][0-9]*);\n  fi\n/g;
const rows=[...split[1].matchAll(rowRE)];
assert.equal(rows.length,32);
assert.equal(split[1].replace(rowRE,''),'\n  return 42;\n}\n');
const combinations=new Set();
for(const [i,m] of rows.entries()){
  const [,requested,scope,result,dead,expect,code]=m;
  assert.equal(Number(code),i+1);
  const key=[requested,scope,result,dead].join(',');
  assert.ok(!combinations.has(key));combinations.add(key);
  const oracle=scope==='true' ? Number(requested)===1&&result==='true'?1:Number(requested)===2&&dead==='true'?2:0 : 0;
  assert.equal(Number(expect),oracle,key);
}
assert.equal(combinations.size,32);
const work=mkdtempSync(join(tmpdir(),'forge-settlement-partitioned-'));
const guest=join(work,'guest.atto');
const invoke=(cmd,args)=>{const r=spawnSync(cmd,args,{cwd:work,encoding:'utf8',timeout:60000,maxBuffer:8<<20});assert.ifError(r.error);assert.equal(r.signal,null);return r;};
const ok=(cmd,args)=>{const r=invoke(cmd,args);assert.equal(r.status,0,cmd+': '+r.stderr);return r.stdout;};
let positive=0,mutants=0;
function check(body,expected){
  writeFileSync(guest,helper+'pub fnc main(): int {\n'+body+'  return 42;\n}\n');
  const asm=ok(compiler,['emit-call-asm','x86_64',guest]);
  assert.ok(asm.trim());assert.equal(ok(compiler,['emit-call-asm','x86_64',guest]),asm);
  writeFileSync(join(work,'guest.s'),asm);
  writeFileSync(join(work,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,1,1}; oresforge_entry_effect(&o); return o.value!='+expected+' || o.tag || o.effect;}\n');
  ok('cc',['-c','guest.s','-o','guest.o']);
  assert.equal(ok('nm',['-u','guest.o']).trim(),'');
  for(const opt of ['-O0','-O2']){
    ok('cc',['-std=c11','-Wall','-Wextra','-Werror',opt,'driver.c','guest.o','-o','guest']);
    assert.equal(ok(join(work,'guest'),[]),'');
    if(expected===42)positive++;else mutants++;
  }
}
try{
  writeFileSync(guest,raw);
  const rejected=invoke(compiler,['emit-call-asm','x86_64',guest]);
  assert.notEqual(rejected.status,0);
  assert.equal(rejected.stdout,'');
  assert.match(rejected.stderr,/callable AST node budget exceeded/);
  for(let start=0;start<32;start+=8){
    const group=rows.slice(start,start+8);
    check(group.map(m=>m[0]).join(''),42);
    for(let i=0;i<group.length;i++){
      const m=group[i],wrong=(Number(m[5])+1)%3;
      const original=m[0],changed=original.replace(') eq '+m[5]+') eq false',') eq '+wrong+') eq false');
      assert.notEqual(changed,original);
      check(group.map((r,j)=>j===i?changed:r[0]).join(''),Number(m[6]));
    }
  }
  assert.equal(positive,8);assert.equal(mutants,64);
  console.log('FORGE_PARTITIONED_SETTLEMENT_PASS rows=32 groups=4 positive_links=8 mutant_links=64 monolithic_denial=1');
}finally{rmSync(work,{recursive:true,force:true});}
