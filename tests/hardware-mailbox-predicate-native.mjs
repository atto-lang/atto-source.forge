// Real Forge scalar compiler -> generated C++ -> native executable.
import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync,rmSync,existsSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
const bytes=readFileSync(new URL('./fixtures/hardware-mailbox-predicate-v1.json',import.meta.url));
assert.equal(createHash('sha1').update('blob '+bytes.length+'\0').update(bytes).digest('hex'),'97b232054b6c68675c1fe49a293754ff46f0a0b5');
const corpus=JSON.parse(bytes), compiler=resolve(process.env.ATTO_FORGE_SCALAR||'build/forge_scalar'), include=resolve('include');
const dir=mkdtempSync(join(tmpdir(),'forge-mailbox-'));
function run(exe,args){
 const r=spawnSync(exe,args,{cwd:dir,encoding:'utf8',timeout:30000});
 assert.ifError(r.error);assert.equal(r.signal,null);assert.equal(r.status,0,r.stderr);
 return r.stdout;
}
try{
 let cases=0;
 for(const row of corpus.rows)for(const [name,expr] of Object.entries(corpus.formulas)){
  const input=join(dir,'main.atto'),cpp=join(dir,'guest.cpp'),exe=join(dir,'guest');
  rmSync(cpp,{force:true});rmSync(exe,{force:true});
  writeFileSync(input,'fnc main(): int { return '+expr.replace(/[a-z_]+/g,k=>{assert.ok(Object.hasOwn(row.inputs,k));return String(row.inputs[k]);})+'; }');
  run(compiler,[input,'-o',cpp]);assert.ok(existsSync(cpp));
  run(process.env.CXX||'c++',['-std=c++20','-O2','-I'+include,cpp,'-o',exe]);assert.ok(existsSync(exe));
  const out=run(exe,[]);assert.equal(out,String(row.expected[name])+'\n',name+' '+JSON.stringify(row.inputs));
  cases++;if(cases===1)assert.throws(()=>assert.equal(out,String(row.expected[name]^1)+'\n'),assert.AssertionError);
 }
 assert.equal(cases,96);console.log('HARDWARE_MAILBOX_FORGE_NATIVE_PASS cases=96 mutant=1');
}finally{rmSync(dir,{recursive:true,force:true});}
