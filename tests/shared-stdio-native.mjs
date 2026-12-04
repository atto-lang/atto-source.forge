// Canonical corpus: actual generated C++ -> native executable, exact provider records.
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
const [forgeArg,cxx,corpus]=process.argv.slice(2);
assert.ok(forgeArg&&cxx&&corpus,'usage: node tests/shared-stdio-native.mjs FORGE CXX CORPUS');
const forge=path.resolve(forgeArg);
const raw=fs.readFileSync(corpus);
const blob=createHash('sha1').update('blob '+raw.length+'\0').update(raw).digest('hex');
assert.equal(blob,'5576bb41898bcad07854216ce9b06f91dc800c76');
const doc=JSON.parse(raw);
assert.deepEqual([doc.positive.length,doc.negative.length],[41,3]);
const dir=fs.mkdtempSync(path.join(os.tmpdir(),'atto-forge-stdio-'));
const source=path.join(dir,'shared.atto'), generated=path.join(dir,'guest.cpp'), provider=path.join(dir,'provider.cpp'), exe=path.join(dir,'guest');
const invoke=(cmd,args)=>{
  const r=spawnSync(cmd,args,{maxBuffer:8<<20,timeout:60000});
  assert.ifError(r.error);assert.equal(r.signal,null);return r;
};
let positive=0,negative=0,records=0,failures=0;
try {
  fs.writeFileSync(provider,`#include <cstddef>
#include <cstdio>
extern "C" int atto_host_stdout_record(const unsigned char* p, std::size_t n) {
  if (!n) return 1;
  for (std::size_t i=0; i<n; ++i)
    if (std::fprintf(stderr, "%02x", static_cast<unsigned>(p[i])) != 2) return 1;
  if (std::fputc('\\n',stderr)==EOF) return 1;
  return std::fwrite(p,1,n,stdout)==n ? 0 : 1;
}
`);
  for(const v of doc.positive){
    fs.writeFileSync(source,v.source,'utf8');
    fs.rmSync(generated,{force:true});
    try{
      const emitted=invoke(forge,['--hosted-static-stdio-v1',source,'-o',generated]);
      assert.equal(emitted.status,0,emitted.stderr.toString());
      assert.ok(fs.statSync(generated).isFile());
    }catch(e){failures++;console.error('EMIT_FAILED',v.id,String(e));continue;}
    for(const opt of ['0','2']){
      try{
        fs.rmSync(exe,{force:true});
        const built=invoke(cxx,['-std=c++20','-Wall','-Wextra','-Werror','-pedantic','-O'+opt,generated,provider,'-o',exe]);
        assert.equal(built.status,0,built.stderr.toString());
        const r=invoke(exe,[]);
        assert.equal(r.status,v.exit_code);
        assert.equal(r.stdout.toString('hex'),v.stdout_utf8_hex);
        assert.equal(r.stderr.toString('ascii'),v.record_utf8_hex.join('\n')+'\n');
        records+=v.record_utf8_hex.length;positive++;
      }catch(e){failures++;console.error('CASE_FAILED',opt,v.id,String(e));}
    }
  }
  for(const v of doc.negative){
    try{
      fs.writeFileSync(source,v.source,'utf8');
      fs.writeFileSync(generated,'sentinel');
      const r=invoke(forge,['--hosted-static-stdio-v1',source,'-o',generated]);
      assert.equal(r.status,2);assert.ok(r.stderr.length>0);
      assert.equal(fs.readFileSync(generated,'utf8'),'sentinel');
      negative++;
    }catch(e){failures++;console.error('NEGATIVE_FAILED',v.id,String(e));}
  }
  console.log('FORGE_SHARED_STDIO_RECEIPT',JSON.stringify({blob,positive,negative,records,failures,scope:'native O0/O2 bytes, provider record boundaries, no empty callbacks'}));
  assert.deepEqual([positive,negative,records,failures],[82,3,242,0]);
}finally{fs.rmSync(dir,{recursive:true,force:true});}
