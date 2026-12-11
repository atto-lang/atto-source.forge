import assert from 'node:assert/strict';
import {readFileSync,writeFileSync,mkdtempSync,rmSync,existsSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
const corpus=JSON.parse(readFileSync(new URL('./fixtures/line-ending-guest-v1.json',import.meta.url),'utf8'));
assert.equal(corpus.schema,'atto-line-ending-guest-v1');
assert.equal(corpus.status,'TEST_PLAN_NOT_EXECUTED');
assert.equal(corpus.cases.length,12);
assert.equal(new Set(corpus.cases.map(c=>c.id)).size,12);
const forge=resolve(process.argv[2]??'build/forge_scalar'),cxx=process.argv[3]??'c++';
const include=resolve('include'),scratch=mkdtempSync(join(tmpdir(),'atto-forge-line-endings-'));
function invoke(exe,args){
  const r=spawnSync(exe,args,{encoding:'utf8',timeout:60000,maxBuffer:1048576});
  assert.ifError(r.error);assert.equal(r.signal,null,exe);
  return r;
}
let positive=0,negative=0;
try{
  for(const c of corpus.cases){
    assert.match(c.id,/^[a-z-]+$/);assert.match(c.sourceHex,/^(?:[0-7][0-9a-f])+$/);
    const source=join(scratch,c.id+'.atto'),cpp=join(scratch,c.id+'.cpp');
    writeFileSync(source,Buffer.from(c.sourceHex,'hex'));
    const r=invoke(forge,[source,'-o',cpp]);
    if(c.expected.kind==='return'){
      assert.equal(c.expected.value,42,c.id);assert.equal(r.status,0,c.id+' '+r.stderr);
      assert.ok(existsSync(cpp),c.id);
      for(const opt of ['-O0','-O2']){
        const binary=join(scratch,c.id+opt);
        const built=invoke(cxx,['-std=c++20','-Wall','-Wextra','-Werror',opt,'-I'+include,cpp,'-o',binary]);
        assert.equal(built.status,0,c.id+' '+built.stderr);
        const guest=invoke(binary,[]);
        assert.equal(guest.status,0,c.id);assert.equal(guest.stdout,'42\n',c.id);
        assert.equal(guest.stderr,'',c.id);positive++;
      }
    }else{
      assert.deepEqual(c.expected,{kind:'reject',phase:'compile'});
      assert.equal(r.status,2,c.id);
      assert.match(r.stderr,/unterminated block comment|E_PARSE_LEXICAL/i,c.id);
      assert.equal(existsSync(cpp),false,c.id);negative++;
    }
  }
  assert.equal(positive,18);assert.equal(negative,3);
  console.log(JSON.stringify({positive,negative}));
}finally{rmSync(scratch,{recursive:true,force:true});}
