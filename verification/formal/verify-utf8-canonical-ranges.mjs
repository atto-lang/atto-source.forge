// Abstract arithmetic proof; not a byte decoder implementation proof.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {spawnSync} from 'node:child_process';
const model = readFileSync(new URL('utf8-canonical-ranges.smt2',import.meta.url),'utf8');
const expected = ['unsat','unsat','unsat','sat','sat','sat'];
function solve(s) {
  const result = spawnSync('z3',['-in','-smt2'],{input:s,encoding:'utf8',timeout:60000,maxBuffer:65536});
  assert.equal(result.error,undefined);
  assert.equal(result.signal,null);
  assert.equal(result.status,0);
  assert.equal(result.stderr,'');
  assert.match(result.stdout,/^(?:(?:un)?sat\n){6}$/);
  return result.stdout.trimEnd().split('\n');
}
assert.deepEqual(solve(model),expected);
const mutants = [
  ['allow-overlong-two','(<= 2 a)','(<= 0 a)',0],
  ['allow-overlong-three','(or (distinct a 0) (>= b 32))','true',1],
  ['allow-surrogates','(or (distinct a 13) (< b 32))','true',1],
  ['allow-overlong-four','(or (distinct a 0) (>= b 16))','true',2],
  ['allow-above-max','(or (distinct a 4) (< b 16))','true',2],
];
for(const [name,old,replacement,i] of mutants){
  assert.equal(model.split(old).length,2,name);
  assert.equal(expected[i],'unsat');
  assert.equal(solve(model.replace(old,replacement))[i],'sat',name);
  console.log('UTF8_MUTANT_DETECTED',name);
}
console.log('UTF8_RANGE_PROOF_PASS unsat=3 sat=3 mutants=5 guest=NOT_EXECUTED');
