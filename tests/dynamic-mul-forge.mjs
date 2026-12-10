import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {mkdtempSync,readFileSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
const MIN=-(1n<<63n),MAX=(1n<<63n)-1n;
const edges=[MIN,MIN+1n,-3037000500n,-3037000499n,-2n,-1n,0n,1n,2n,3037000499n,3037000500n,MAX-1n,MAX];
export const rows=edges.flatMap(a=>edges.map(b=>({a,b,p:a*b})));
assert.equal(rows.length,169);
assert.equal(rows.filter(({p})=>p>=MIN&&p<=MAX).length,99);
const hash=x=>createHash('sha256').update(x).digest('hex');
export function verify(out,p){
  assert.ifError(out.error);
  assert.equal(out.stderr,'');
  if(p>=MIN&&p<=MAX){
    assert.equal(out.signal,null);assert.equal(out.status,0);
    assert.equal(out.stdout,String(p)+'\n');
  }else{
    assert.equal(out.signal,'SIGILL');assert.equal(out.status,null);
    assert.equal(out.stdout,'');
  }
}
export function execute(exe){
  for(const {a,b,p} of rows)verify(spawnSync(exe,[String(a),String(b)],{encoding:'utf8',timeout:5000,maxBuffer:4096}),p);
  return 169;
}
function main(){
  if(process.argv[2]==='--inventory'&&process.argv.length===3){
    console.log('FORGE_DYNAMIC_MUL_INVENTORY cases=169 values=99 overflows=70 compiler=NOT_EXECUTED');return;
  }
  assert.equal(process.argv.length,4,'expected compiler and C driver paths');
  assert.equal(process.platform,'linux');assert.equal(process.arch,'x64');
  const compiler=resolve(process.argv[2]),driver=resolve(process.argv[3]);
  const compilerHash=hash(readFileSync(compiler)),driverHash=hash(readFileSync(driver));
  const work=mkdtempSync(join(tmpdir(),'atto-forge-dynamic-mul-'));
  try{
    const source=join(work,'main.atto'),asm=join(work,'guest.s');
    writeFileSync(source,'pub fnc main(a:int,b:int,c:int):int{return a*b;}\n',{flag:'wx'});
    const built=spawnSync(compiler,['emit-runtime-asm','x86_64',source],{encoding:'utf8',timeout:30000,maxBuffer:1048576});
    assert.ifError(built.error);assert.equal(built.signal,null);assert.equal(built.status,0,built.stderr);assert.equal(built.stderr,'');
    assert.match(built.stdout,/imulq/);assert.match(built.stdout,/jo \.Loresforge_overflow/);
    writeFileSync(asm,built.stdout,{flag:'wx'});
    const results=[];
    for(const opt of ['-O0','-O2']){
      const exe=join(work,'guest'+opt);
      const link=spawnSync('cc',[opt,'-std=c11','-Wall','-Wextra','-Werror',driver,asm,'-o',exe],{encoding:'utf8',timeout:30000});
      assert.ifError(link.error);assert.equal(link.status,0,link.stderr);
      assert.equal(execute(exe),169);
      results.push({host_opt:opt,executable_sha256:hash(readFileSync(exe))});
    }
    assert.equal(hash(readFileSync(compiler)),compilerHash);assert.equal(hash(readFileSync(driver)),driverHash);
    console.log(JSON.stringify({compiler_sha256:compilerHash,driver_sha256:driverHash,source_sha256:hash(readFileSync(source)),asm_sha256:hash(readFileSync(asm)),results}));
    console.log('FORGE_DYNAMIC_MUL_PASS cases=338 values=198 overflows=140');
  }finally{rmSync(work,{recursive:true,force:true});}
}
if(process.argv[1]&&resolve(process.argv[1])===fileURLToPath(import.meta.url))main();
