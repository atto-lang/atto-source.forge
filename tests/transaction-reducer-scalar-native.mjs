import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync,rmSync,existsSync} from 'node:fs';
import {createHash} from 'node:crypto';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
const bytes=readFileSync(new URL('./fixtures/transaction-reducer-scalar-v1.json',import.meta.url));
assert.equal(createHash('sha1').update('blob '+bytes.length+'\0').update(bytes).digest('hex'),'5aa0a6c7b9c5ef2e308024e3b65d48f2722ecac8');
const corpus=JSON.parse(bytes),compiler=resolve(process.env.ATTO_FORGE_SCALAR||'build/forge_scalar'),include=resolve('include');
const dir=mkdtempSync(join(tmpdir(),'forge-reducer-'));
function run(exe,args){
  const r=spawnSync(exe,args,{cwd:dir,encoding:'utf8',timeout:30000});
  assert.ifError(r.error);assert.equal(r.signal,null);assert.equal(r.status,0,r.stderr);
  return r.stdout;
}
try {
  assert.equal(corpus.rows.length,16);
  let executed=0;
  for(const row of corpus.rows) for(const [name,formula] of Object.entries(corpus.formulas)){
    const expr=formula.replace(/[a-z_]+/g,k=>{assert.ok(Object.hasOwn(row.inputs,k));return String(row.inputs[k]);});
    const input=join(dir,'main.atto'),cpp=join(dir,'guest.cpp'),exe=join(dir,'guest');
    rmSync(cpp,{force:true});rmSync(exe,{force:true});
    writeFileSync(input,'fnc main(): int { return '+expr+'; }');
    run(compiler,[input,'-o',cpp]);assert.ok(existsSync(cpp));
    run(process.env.CXX||'c++',['-std=c++20','-O2','-I'+include,cpp,'-o',exe]);assert.ok(existsSync(exe));
    assert.equal(run(exe,[]),String(row.expected[name])+'\n',name+' '+JSON.stringify(row.inputs));
    executed++;
  }
  assert.equal(executed,64);
  console.log('PASS SCALAR_REDUCER_FORGE executed=64');
} finally {rmSync(dir,{recursive:true,force:true});}
