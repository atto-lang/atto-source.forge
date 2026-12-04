// Real restricted Forge native scalar guests; not actor instrumentation or full runtime qualification.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {readFileSync,writeFileSync,mkdtempSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
const compiler=resolve(process.argv[2] ?? '');
assert.equal(process.argv.length,3,'usage: node test.mjs /path/to/oresforge');
const policy=readFileSync(new URL('../core/perf_policy.atto',import.meta.url),'utf8');
const vectors=readFileSync(new URL('./fixtures/perf-policy-v1/vectors.tsv',import.meta.url),'utf8');
const hash=x=>createHash('sha256').update(x).digest('hex');
const groups={sample:['perf_should_sample',2,true],probe:['perf_valid_probe',1,true],duration:['perf_duration_ns',2,false],admit:['perf_can_record',3,true],drop:['perf_next_dropped',1,false]};
const scalar=s=>s==='true'||s==='false'?s:s==='-9223372036854775808'?'(-9223372036854775807 - 1)':BigInt(s).toString();
const rows=vectors.trimEnd().split('\n').filter(x=>!x.startsWith('#')).map(line=>{
  const fields=line.split('|'); assert.equal(fields.length,3,line);
  const [op,raw,expected]=fields;
  assert.ok(Object.hasOwn(groups,op),line);
  const [name,arity,bool]=groups[op];
  const args=raw.split(','); assert.equal(args.length,arity,line);
  const start=policy.indexOf('pub fnc '+name+'('); assert.ok(start>=0,line);
  const stop=policy.indexOf('\n  }',start); assert.ok(stop>start,line);
  const body=policy.slice(start,stop+4);
  const call=name+'('+args.map(scalar).join(', ')+')';
  if(bool) assert.ok(expected==='true'||expected==='false',line);
  const condition=bool?(expected==='true'?call:'!('+call+')'):'('+call+') eq '+scalar(expected);
  return {key:op+'|'+raw,line,source:body+'\npub fnc main():int { if '+condition+' then return 42; fi return 1; }\n'};
});
assert.equal(rows.length,53);assert.equal(new Set(rows.map(r=>r.key)).size,53);
const driver='#include <stdint.h>\n#include <stdio.h>\nstruct outcome { int64_t value; uint64_t tag, effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void) { struct outcome o={-1,1,1}; oresforge_entry_effect(&o); if(o.value!=42 || o.tag || o.effect) return 1; puts("42"); return 0; }\n';
const dir=mkdtempSync(join(tmpdir(),'forge-perf-'));
const failures=[];let executed=0;
const run=(cmd,args)=>{
  const r=spawnSync(cmd,args,{cwd:dir,encoding:'utf8',timeout:30000,maxBuffer:4*1024*1024});
  if(r.error||r.signal||r.status!==0)throw Error(JSON.stringify({cmd,args,error:String(r.error??''),signal:r.signal,status:r.status,stdout:r.stdout,stderr:r.stderr}));
  return r.stdout;
};
try {
  writeFileSync(join(dir,'driver.c'),driver);
  console.log(JSON.stringify({policy_sha256:hash(policy),vectors_sha256:hash(vectors),compiler_sha256:hash(readFileSync(compiler))}));
  for(const [i,row] of rows.entries()){
    const stem='case-'+(i+1);
    try{
      writeFileSync(join(dir,stem+'.atto'),row.source);
      const asm=run(compiler,['emit-call-asm','x86_64',join(dir,stem+'.atto')]);
      assert.ok(asm.trim(),row.line);
      writeFileSync(join(dir,stem+'.s'),asm);
      const cc=process.env.CC??'cc';
      run(cc,['-c',stem+'.s','-o',stem+'.o']);
      assert.equal(run('nm',['-u',stem+'.o']).trim(),'',row.line+' external guest dependency');
      for(const opt of ['-O0','-O2']){
        try{
          const bin=stem+opt;
          run(cc,['-std=c11','-Wall','-Wextra','-Werror',opt,'driver.c',stem+'.o','-o',bin]);
          assert.equal(run(join(dir,bin),[]),'42\n',row.line);
          executed++;
          console.log(JSON.stringify({row:i+1,opt,source_sha256:hash(row.source),asm_sha256:hash(asm),binary_sha256:hash(readFileSync(join(dir,bin))),result:42}));
        }catch(e){failures.push(row.line+' '+opt+': '+String(e));}
      }
    }catch(e){failures.push(row.line+': '+String(e));}
  }
  // Do not silently admit a lone semicolon or a different delimiter.
  for(const [id,body] of [
    ['semicolon-then','if true; then return 42; fi return 0;'],
    ['semicolon-without-do','if true; return 42; fi return 0;'],
    ['semicolon-brace','if true; { return 42; } return 0;'],
    ['missing-fi','if true; do return 42;']
  ]){
    const path=join(dir,id+'.atto');
    writeFileSync(path,'pub fnc main():int { '+body+' }\n');
    const r=spawnSync(compiler,['emit-call-asm','x86_64',path],{cwd:dir,encoding:'utf8',timeout:30000});
    assert.ifError(r.error);assert.equal(r.signal,null,id);
    assert.notEqual(r.status,0,id);assert.equal(r.stdout,'',id);
    assert.ok(r.stderr.trim(),id);
  }
  assert.equal(failures.length,0,failures.join('\n'));
  assert.equal(executed,106);
  console.log('FORGE_PERF_NATIVE_PASS vectors=53 native_executions=106 host_driver_optimization=O0,O2');
}finally{rmSync(dir,{recursive:true,force:true});}
