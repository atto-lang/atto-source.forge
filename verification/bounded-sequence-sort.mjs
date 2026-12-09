import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {mkdtempSync,readFileSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {fileURLToPath} from 'node:url';
const root=fileURLToPath(new URL('../',import.meta.url));
const tmp=mkdtempSync(join(tmpdir(),'atto-forge-sort-'));
const cxx=process.env.CXX||'g++';
const flags=['-std=c++20','-O2','-Wall','-Wextra','-Werror'];
if(process.env.SANITIZE==='1')flags.push('-fsanitize=address,undefined');
function run(cmd,args,input,ok=0){const r=spawnSync(cmd,args,{input,encoding:'utf8',timeout:30000,maxBuffer:32*1024*1024});assert.equal(r.error,undefined);assert.equal(r.status,ok,r.stderr);return r.stdout;}
function source(xs,op,extra='',decl='val Array<int> slots',selector='0'){
 const seq=decl.startsWith('val')?'['+xs.join(',')+']':'tuple('+xs.join(',')+')';
 return `fnc selector(): int {return ${selector};} pub fnc main(): void {${decl} = ${seq}; val int index = selector(); ${extra}${op} ${xs.map((_,i)=>`stdio.println(slots[${i}]);`).join(' ')} return;}`;
}
function oracle(xs,desc){return xs.slice().sort((a,b)=>a===b?0:(a<b?-1:1)*(desc?-1:1)).map(String).join('\n')+'\n';}
try{
 const emitter=join(tmp,'emitter');
 run(cxx,[...flags,'-I',root,join(root,'verification/bounded-sequence-sort-driver.cpp'),'-o',emitter]);
 const samples=[];
 for(let n=1,p=3;n<=5;n++,p*=3)for(let k=0;k<p;k++){
  let x=k;const xs=[];for(let j=0;j<n;j++){xs.push(BigInt(x%3-1));x=Math.floor(x/3);}
  for(const [op,desc] of [['Integer.sort(slots);',false],['slots.sort_desc();',true]])samples.push({src:source(xs,op),out:oracle(xs,desc),status:0});
 }
 const extremes=[9223372036854775807n,-9223372036854775808n,0n,1n,-1n,0n,2n,3n,5n,4n,7n,6n,9n,8n,10n,-9n];
 samples.push({src:source(extremes,'slots.sort();'),out:oracle(extremes,false),status:0});
 for(let i=0;i<3;i++){const a=[3n,1n,2n];const updated=a.slice();updated[i]=-7n;samples.push({src:source(a,'Integer.sort(slots); slots.sort_desc();','slots[index] = -7; ','val Array<int> slots',String(i)),out:oracle(updated,true),status:0});}
 for(const i of ['-1','3','9223372036854775807','-9223372036854775808'])samples.push({src:source([3n,1n,2n],'slots.sort();','slots[index] = -7; ','val Array<int> slots',i),out:'',status:10});
 samples.push({src:source([3n,1n,2n],''),out:'3\n1\n2\n',status:0});
 samples.push({src:source([3n,1n,2n],'','slots[index] = 9; ','val Array<int> slots','1'),out:'3\n9\n2\n',status:0});
 samples.push({src:source([3n,1n,2n],'','','const slots'),out:'3\n1\n2\n',status:0});
 const srcs=[];let expected='';let calls='';let decls='';
 for(const [i,c] of samples.entries()){
  const asm=run(emitter,[],c.src);
  // Only symbol names are changed to combine independently emitted guests.
  // Each closed native entry is invoked and its exact output/status checked.
  srcs.push(asm.replaceAll('.Lseq',`.Lcase${i}_seq`).replaceAll('atto_sequence_run',`atto_case${i}_run`).replace(/\bmain\b/g,`atto_case${i}_main`));
  decls+=`extern int atto_case${i}_main(void);\n`;
  calls+=`printf("CASE ${i}\\n"); if (atto_case${i}_main()!=${c.status}) return 1;\n`;
  expected+=`CASE ${i}\n`+c.out;
 }
 const asm=join(tmp,'batch.s'),runner=join(tmp,'runner.c'),binary=join(tmp,'guests');
 writeFileSync(asm,srcs.join('\n'));writeFileSync(runner,'#include <stdio.h>\n'+decls+'int main(void){\n'+calls+'return 0;}\n');
 run('cc',['-O2',asm,runner,'-o',binary]);assert.equal(run(binary,[]),expected);
 const bad=['Integer.sort(pair);','Integer.sort(slots,slots);','Integer.sort();','Integer.sort_desc(slots);','Boolean.sort(slots);','slots.sort(index);','slots.sort_by(index);','slots.sort_desc(index);','slots.sort;','slots.sort(); slots.unknown();'].map(op=>source([3n,1n],op));
 for(const op of ['Integer.sort(slots);','slots.sort();','slots.sort_desc();'])bad.push(source([3n,1n],op,'','const slots'));
 bad.push(source([3n,1n],'slots.sort();','','val Array<bool> slots'));
 for(const src of bad)assert.equal(run(emitter,[],src,1),'');
 // Optional byte-identical shared fixtures, individually linked without symbol rewriting.
 let pinned=0;
 if(process.env.ATTO_SORT_FIXTURES){
  for(const [name,out] of [['bounded-i64-static-ascending','-1\n-1\n0\n2\n3\n'],['bounded-i64-generic-descending','3\n2\n0\n-1\n-1\n']]){
   const s=readFileSync(join(process.env.ATTO_SORT_FIXTURES,name+'.atto'),'utf8');const emitted=run(emitter,[],s);writeFileSync(asm,emitted);run('cc',[asm,'-o',binary]);assert.equal(run(binary,[]),out);pinned++;
  }
  assert.equal(run(emitter,[],readFileSync(join(process.env.ATTO_SORT_FIXTURES,'bounded-i64-immutable-tuple-reject.atto'),'utf8'),1),'');pinned++;
 }
 console.log(`native_guests=${samples.length} exhaustive=726 profile_rejects=${bad.length} shared_fixtures=${pinned}`);
}finally{rmSync(tmp,{recursive:true,force:true});}
