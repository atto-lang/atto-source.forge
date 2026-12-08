import assert from 'node:assert/strict';
import {mkdtempSync,writeFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join,resolve} from 'node:path';
import {spawnSync} from 'node:child_process';
const compiler=resolve(process.argv[2]);
const root=mkdtempSync(join(tmpdir(),'forge-observe-'));
const run=(cmd,args)=>{const r=spawnSync(cmd,args,{cwd:root,encoding:'utf8',timeout:30000});assert.ifError(r.error);assert.equal(r.status,0,r.stderr);return r.stdout;};
const predicate=`fnc admit(int old, int report, int previous, int sequence): int {
  if sequence eq 0 then return 0; fi
  if previous eq sequence then
    if old eq report then
      if old > 1 then
        if old < 5 then return 2; fi
      fi
    fi
    return 0;
  fi
  if sequence > previous then
    if old eq 1 then
      if report > 1 then
        if report < 5 then return 1; fi
      fi
    fi
    if old eq 2 then
      if report > 2 then
        if report < 5 then return 1; fi
      fi
    fi
  fi
  return 0;
}
`;
const values=[0n,1n,2n,9007199254740993n,9223372036854775807n];
const cases=[];
for(let old=-1;old<5;old++)for(let report=0;report<5;report++) {
  for(const [i,j] of [[0,0],[0,1],[1,1],[2,1],[2,3],[3,4],[4,4]]) {
    const want=j===0?0:i===j&&old===report&&old>=2?2:j>i&&((old===1&&report>=2)||(old===2&&report>=3))?1:0;
    cases.push([old,report,values[i],values[j],want]);
  }
}
let native=0,guests=0,counts=[0,0,0];
try {
  for(let i=0;i<cases.length;i+=3) {
    const group=cases.slice(i,i+3);
    const body=group.map(([old,report,previous,sequence,want])=>
      'if (admit('+old+','+report+','+previous+','+sequence+') eq '+want+') eq false then return 1; fi').join('\n');
    writeFileSync(join(root,'guest.atto'),predicate+'pub fnc main(): int {\n'+body+'\nreturn 42;\n}');
    const asm=run(compiler,['emit-call-asm','x86_64',join(root,'guest.atto')]);
    assert.ok(asm.trim());
    writeFileSync(join(root,'guest.s'),asm);
    writeFileSync(join(root,'driver.c'),'#include <stdint.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={0,1,1}; oresforge_entry_effect(&o); return o.value!=42 || o.tag || o.effect;}\n');
    run('cc',['-c','guest.s','-o','guest.o']);
    assert.equal(run('nm',['-u','guest.o']).trim(),'');
    for(const opt of ['-O0','-O2']) {
      run('cc',['-std=c11',opt,'driver.c','guest.o','-o','guest']);
      run(join(root,'guest'),[]);native+=group.length;
    }
    guests++;
    for(const row of group)counts[row[4]]++;
  }
  console.log(JSON.stringify({guests,distinctCases:cases.length,nativeComparisons:native,rejected:counts[0],advanced:counts[1],replayed:counts[2]}));
} finally {rmSync(root,{recursive:true,force:true});}
