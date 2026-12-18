import assert from 'node:assert/strict';
import {mkdtempSync,writeFileSync,rmSync,existsSync,realpathSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {spawnSync} from 'node:child_process';
const compiler=realpathSync(process.env.FORGE_SCALAR??'build/forge_scalar');
const inc=realpathSync('include');
const dir=mkdtempSync(join(tmpdir(),'forge-value-recur-'));
function run(cmd,args){const r=spawnSync(cmd,args,{encoding:'utf8',timeout:30000,maxBuffer:4194304});assert.ifError(r.error);assert.equal(r.signal,null);return r;}
function compile(source){const src=join(dir,'guest.atto'),cpp=join(dir,'guest.cpp');rmSync(cpp,{force:true});writeFileSync(src,source);return {r:run(compiler,[src,'-o',cpp]),src,cpp};}
let count=0;
try{
 const maps=[];
 for(let n=1;n<=2;n++)for(let x=0;x<(n+1)**n;x++){let q=x;maps.push(Array.from({length:n},()=>{const r=q%(n+1);q=Math.floor(q/(n+1));return r}));}
 maps.push([1,2,0],[1,0,1],[1,2,3],[1,0,3,2,5,4],[1,2,3,4,5,0],[1,1,1,6,0,4]);
 for(const refs of maps)for(const rounds of [1,3]){
  const n=refs.length,names=Array.from({length:n},(_,i)=>'a'+i);
  let values=names.map((_,i)=>i+1);
  const init=names.map((v,i)=>'val '+v+':int='+values[i]).join(',');
  for(let i=0;i<rounds;i++)values=refs.map(r=>r===n?7:values[r]);
  const source='pub fnc main():int {return loop (val i:int=0,'+init+') {if i >= '+rounds+' {break '+names.map((v,i)=>v+'*'+10**i).join('+')+';} recur(i+1,'+refs.map(r=>r===n?'7':names[r]).join(',')+');};}';
  const {r,cpp,src}=compile(source);
  assert.equal(r.status,0,source+' '+r.stderr);
  assert.equal(run(compiler,['--check',src]).status,0,source);
  const exe=join(dir,'guest');
  const built=run('g++',['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=undefined','-fno-sanitize-recover=all','-I',inc,cpp,'-o',exe]);
  assert.equal(built.status,0,built.stderr);
  const guest=run(exe,[]);assert.equal(guest.status,0,guest.stderr);
  assert.equal(guest.stdout,values.reduce((s,v,i)=>s+v*10**i,0)+'\n',source);assert.equal(guest.stderr,'');count++;
 }
 assert.equal(count,34);
 const base='pub fnc main():int {return loop (val i:int=0,val a:int=1) {if i >= 1 {break a;} recur(i+1,a);};}';
 for(const bad of [base.replace('val a:int=1','val i:int=1'),base.replace('recur(i+1,a)','recur(i+1)'),base.replace('recur(i+1,a)','recur(i+1,a,a)'),base.replace('recur(i+1,a)','recur(i+1,z)'),base.replace('val a:int=1','let a:int=1'),base.replace('val a:int=1','val a:bool=1'),base+' fnc trailing():int {return 1;}']){
  const {r,cpp,src}=compile(bad);assert.equal(r.status,2,bad);assert.ok(!existsSync(cpp));assert.equal(run(compiler,['--check',src]).status,2,bad);
 }
 const trap='pub fnc main():int {return loop (val i:int=0,val a:int=9223372036854775807) {if i >= 1 {break i;} recur(i+1,a+1);};}';
 for(const [s,status,out,err] of [[trap,70,'','E_OVERFLOW\n'],[trap.replace('i >= 1','i >= 0'),0,'0\n','']]){
  const {r,cpp}=compile(s);assert.equal(r.status,0,r.stderr);const exe=join(dir,'guest');
  const built=run('g++',['-std=c++20','-O1','-I',inc,cpp,'-o',exe]);assert.equal(built.status,0,built.stderr);
  const result=run(exe,[]);assert.equal(result.status,status);assert.equal(result.stdout,out);assert.equal(result.stderr,err);
 }
 console.log('FORGE_VALUE_RECUR_PASS guests='+count+' denials=7 eager_trap=1 lazy_break=1');
}finally{rmSync(dir,{recursive:true,force:true});}
