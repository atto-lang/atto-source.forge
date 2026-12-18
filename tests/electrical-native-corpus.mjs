import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
const root=resolve(import.meta.dirname,'..');
const work=mkdtempSync(join(tmpdir(),'atto-forge-electrical-'));
const cxx=process.env.CXX||'c++';
const run=(exe,args)=>{const r=spawnSync(exe,args,{encoding:'utf8',timeout:60000});if(r.error)throw r.error;assert.equal(r.signal,null);return r;};
try{
  const driver=join(work,'emit.cpp'),emitter=join(work,'emit');
  writeFileSync(driver,'#include "atto/scalar_emit.hpp"\n#include <iostream>\n#include <iterator>\nint main(){std::string source((std::istreambuf_iterator<char>(std::cin)),{});auto p=atto::forge::scalar::parse_source(source);if(!p.ok()){std::cerr<<atto::forge::scalar::parse_error_name(p.error)<<"\\n";return 1;}auto c=atto::forge::scalar::emit_cpp_source(source);if(!c)return 2;std::cout<<*c;}\n');
  const build=run(cxx,['-std=c++20','-O1','-I'+join(root,'include'),'-I'+root,driver,'-o',emitter]);assert.equal(build.status,0,build.stderr);
  const rows=readFileSync(join(root,'tests/fixtures/electrical-dimensions-v1.tsv'),'utf8').trim().split('\n').filter(x=>!x.startsWith('#')).map(x=>x.split('\t'));
  assert.equal(rows.length,27);assert.equal(new Set(rows.map(r=>r[0])).size,27);
  const counts={value:0,diagnostic:0,arithmeticFailure:0};
  for(const [id,kind,want,source] of rows){
    assert.ok(Object.hasOwn(counts,kind));counts[kind]++;
    const e=spawnSync(emitter,[],{input:source,encoding:'utf8',timeout:10000});if(e.error)throw e.error;
    if(kind==='diagnostic'){assert.equal(e.status,1,id+': '+e.stderr);assert.equal(e.stdout,'');assert.equal(e.stderr.trim(),want,id);continue;}
    assert.equal(e.status,0,id+': '+e.stderr);
    const cpp=join(work,'guest.cpp'),binary=join(work,'guest');writeFileSync(cpp,e.stdout);
    const b=run(cxx,['-std=c++20','-O1','-I'+join(root,'include'),'-I'+root,cpp,'-o',binary]);assert.equal(b.status,0,id+': '+b.stderr);
    const g=run(binary,[]);
    if(kind==='value'){assert.equal(g.status,0,id);assert.equal(g.stdout.trim(),want,id);assert.equal(g.stderr,'',id);}
    else {const [status,err]=want==='divisionByZero'?[71,'E_DIVZERO']:[70,'E_OVERFLOW'];assert.equal(g.status,status,id);assert.equal(g.stdout,'',id);assert.equal(g.stderr.trim(),err,id);}
    console.log('ELECTRICAL_NATIVE_PASS '+id);
  }
  assert.deepEqual(counts,{value:17,diagnostic:8,arithmeticFailure:2});
}finally{rmSync(work,{recursive:true,force:true});}
