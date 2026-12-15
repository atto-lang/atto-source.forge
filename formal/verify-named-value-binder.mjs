// Mathematical reference only; not compiler refinement.
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {spawnSync} from 'node:child_process';
const read = name => readFileSync(new URL(name,import.meta.url),'utf8');
function solve(s,n) {
  const r = spawnSync('z3',['-in','-smt2'],{input:s,encoding:'utf8',timeout:60000,maxBuffer:65536});
  assert.equal(r.error,undefined); assert.equal(r.signal,null);
  assert.equal(r.status,0); assert.equal(r.stderr,'');
  assert.ok(r.stdout.endsWith('\n'));
  const rows = r.stdout.slice(0,-1).split('\n');
  assert.equal(rows.length,n);
  assert.ok(rows.every(x => x==='sat'||x==='unsat'));
  return rows;
}
const four = read('named-value-binder-permutation.smt2');
const step = read('named-value-binder-step.smt2');
const fourExpected = ['sat','unsat','unsat','unsat','sat','sat'];
const stepExpected = ['sat','unsat','unsat','unsat','unsat','unsat','sat','sat','sat','unsat','unsat'];
assert.deepEqual(solve(four,6),fourExpected);
assert.deepEqual(solve(step,11),stepExpected);
const mutants = [
  ['duplicate-slot','(not (select used slot))','true',1],
  ['positional-after-named','(and (not named-seen) (= slot t))','(= slot t)',4],
  ['positional-out-of-order','(and (not named-seen) (= slot t))','(not named-seen)',4],
  ['unknown-name','(ite named known-label','(ite named true',9],
  ['invalid-range','(<= 0 slot) (< slot n)','true true',10],
  ['overwrite-prior','(store bindings t slot)','(store bindings p slot)',2],
  ['debit-rejected','(ite accept (store used slot true) used)','(store used slot true)',5],
  ['omit-new-occupancy','(ite accept (store used slot true) used)','used',3],
];
for(const [name,old,replacement,i] of mutants){
  assert.equal(step.split(old).length,2,name);
  assert.equal(stepExpected[i],'unsat');
  assert.equal(solve(step.replace(old,replacement),11)[i],'sat',name);
  console.log('NAMED_BINDER_MUTANT_DETECTED',name);
}
console.log('NAMED_BINDER_PROOF_PASS unsat=10 sat=7 mutants=8 guest=NOT_EXECUTED');
