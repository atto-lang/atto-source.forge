// Real Forge CLI -> assembly -> ELF, with the pinned LLVM trusted slab carrier.
// No source or golden rewriting; only main renamed for carrier linkage.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {mkdtempSync,writeFileSync,readFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
const [binArg,carrierArg,includeArg,fixturesArg]=process.argv.slice(2);
assert.ok(binArg&&carrierArg&&includeArg&&fixturesArg);
const bin=resolve(binArg),carrier=resolve(carrierArg),include=resolve(includeArg),fixtures=resolve(fixturesArg);
const dir=mkdtempSync(join(tmpdir(),'forge-sort-storage-'));
const run=(cmd,args)=>{const r=spawnSync(cmd,args,{encoding:'utf8',timeout:60000,maxBuffer:4*1024*1024});assert.ifError(r.error);assert.equal(r.signal,null,cmd+': '+r.stderr);return r;};
const ok=(cmd,args)=>{const r=run(cmd,args);assert.equal(r.status,0,cmd+': '+r.stderr);return r.stdout;};
const oracle=(xs,desc)=>xs.slice().sort((a,b)=>a===b?0:(a<b?-1:1)*(desc?-1:1)).map(String).join('\n')+'\n';
function source(xs,ops,selector=0){
  return 'fnc selector(): int {return '+selector+';} pub fnc main(): void {val Array<int> slots = ['+xs.join(',')+']; val int index = selector(); '+ops+' '+xs.map((_,i)=>'stdio.println(slots['+i+']);').join(' ')+' return;}';
}
const cases=[];
for(let n=1,p=3;n<=3;n++,p*=3)for(let k=0;k<p;k++){
  let q=k;const xs=[];for(let j=0;j<n;j++){xs.push(BigInt(q%3-1));q=Math.floor(q/3);}
  for(const [op,desc] of [['Integer.sort(slots);',false],['slots.sort_desc();',true]])cases.push({s:source(xs,op),out:oracle(xs,desc),status:0,index:0});
}
const extremes=[9223372036854775807n,-9223372036854775808n,0n,1n,-1n,0n,2n,3n,5n,4n,7n,6n,9n,8n,10n,-9n];
cases.push({s:source(extremes,'slots.sort();'),out:oracle(extremes,false),status:0,index:0});
cases.push({s:source(extremes,'slots.sort_desc();'),out:oracle(extremes,true),status:0,index:0});
cases.push({s:source([3n,1n,2n],'slots[index] = -7; slots.sort(); stdio.println(slots[0]); slots.sort_desc();',1),out:'-7\n3\n2\n-7\n',status:0,index:1});
for(const i of [-1,3])cases.push({s:source([3n,1n,2n],'slots.sort(); slots[index] = -7;',i),out:'',status:10,index:i});
for(const [name,out] of [['bounded-i64-static-ascending','-1\n-1\n0\n2\n3\n'],['bounded-i64-generic-descending','3\n2\n0\n-1\n-1\n']])cases.push({s:readFileSync(join(fixtures,name+'.atto'),'utf8'),out,status:0,index:0,shared:true});
let stack=0,heap=0,exhaustion=0,rejected=0;
try{
 const file=join(dir,'guest.atto'),asm=join(dir,'guest.s'),obj=join(dir,'guest.o'),exe=join(dir,'guest');
 for(const opt of ['-O0','-O2']){
  const co=join(dir,'carrier'+opt+'.o');
  ok('clang++',['-std=c++17',opt,'-I'+include,'-c',carrier,'-o',co]);
  for(const c of cases){
   writeFileSync(file,c.s);
   const plain=ok(bin,['emit-sequence-asm','x86_64',file]);
   const backed=ok(bin,['emit-sequence-heap32-asm-v1','x86_64',file]);
   assert.ok(!plain.includes('atto_sequence_heap32'));
   assert.ok(backed.includes('atto_sequence_heap32_acquire@PLT'));
   assert.equal(backed.split('call atto_sequence_heap32_release@PLT').length,3);
   // The only allowed negative frame offsets in Heap32 are selector and lent pointer.
   for(const m of backed.matchAll(/-(\d+)\(%rbp\)/g))assert.ok(m[1]==='8'||m[1]==='16',m[0]);
   writeFileSync(asm,plain);ok('clang',[opt,asm,'-o',exe]);
   const a=run(exe,[]);assert.deepEqual([a.status,a.stdout,a.stderr],[c.status,c.out,'']);stack++;
   writeFileSync(asm,backed);ok('clang',[opt,'-c',asm,'-o',obj]);
   ok('objcopy',['--redefine-sym','main=atto_fixture_closed_main',obj]);
   ok('clang++',[opt,co,obj,'-o',exe]);
   const sel=plain.match(/\.Lseq_selector:\n  movabsq \$(-?\d+), %rax\n  ret\n/);assert.ok(sel);
   const b=run(exe,[sel[1]]);assert.deepEqual([b.status,b.stdout,b.stderr],[a.status,a.stdout,a.stderr]);heap++;
   const e=run(exe,[sel[1],'exhausted']);assert.deepEqual([e.status,e.stdout,e.stderr],[12,'','']);exhaustion++;
  }
 }
 const bad=readFileSync(join(fixtures,'bounded-i64-immutable-tuple-reject.atto'),'utf8');
 for(const s of [bad,source([3n,1n],'slots.sort(index);'),source([3n,1n],'Boolean.sort(slots);')]){
  writeFileSync(file,s);
  for(const mode of ['emit-sequence-asm','emit-sequence-heap32-asm-v1']){
   const r=run(bin,[mode,'x86_64',file]);assert.notEqual(r.status,0);assert.equal(r.stdout,'');rejected++;
  }
 }
 assert.deepEqual([stack,heap,exhaustion,rejected],[170,170,170,6]);
 console.log('FORGE_SORT_STORAGE_PASS stack=170 heap32=170 exhaustion=170 rejects=6');
}finally{rmSync(dir,{recursive:true,force:true});}
