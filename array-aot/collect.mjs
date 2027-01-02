#!/usr/bin/env node
// The suites compile one guest at a time, including expected denials.
import assert from 'node:assert/strict';
import {existsSync,readFileSync,appendFileSync} from 'node:fs';
import {join} from 'node:path';
import {spawnSync} from 'node:child_process';

const {FORGE_EMITTER,WASM_EMITTER,FORGE_BATCH}=process.env;
const [input,flag,output]=process.argv.slice(2);
assert.equal(flag,'-o');
const lines=join(FORGE_BATCH,'calls');
const id=existsSync(lines)?readFileSync(lines,'utf8').trim().split('\n').length:0;
const file=join(FORGE_BATCH,'Guest'+id+'.s');
function invoke(command,out){
  const p=spawnSync(command,[input,flag,out],{encoding:'utf8',timeout:15000});
  assert.ifError(p.error);
  assert.equal(p.signal,null,p.stderr);
  return p;
}
const wasm=invoke(WASM_EMITTER,output);
const forge=invoke(FORGE_EMITTER,file);
if(wasm.status!==0){
  const error=wasm.stderr.match(/\bE_(?:MOVED|BORROW)\b/)?.[0];
  assert.ok(error,wasm.stderr);
  assert.equal(forge.status,1,forge.stderr);
  assert.ok(forge.stderr.includes(error),forge.stderr);
  assert.ok(!existsSync(file));
  appendFileSync(join(FORGE_BATCH,'rejected'),error+'\n');
  process.stderr.write(wasm.stderr);
  process.exitCode=wasm.status;
}else{
  assert.equal(forge.status,0,forge.stderr);
  const mod=new WebAssembly.Module(readFileSync(output));
  const guest=new WebAssembly.Instance(mod,{}).exports;
  const value=guest.main();
  assert.equal(guest.panic_code.value,0);
  appendFileSync(lines,String(value)+'\n');
}
