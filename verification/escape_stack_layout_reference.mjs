// Bounded candidate-layout model, independent byte-by-byte alignment oracle.
// Frame base assumed aligned to 64 bytes. No code generation authority.
const alignments=[1,2,4,8,16,32,64];
let cases=0, oldFalseAdmission=0;
for(let budget=1;budget<=192;budget++){
  for(let used=0;used<=budget;used++){
    for(const a of alignments)for(let size=1;size<=64;size++){
      const remain=budget-used,mask=a-1;
      const pad=(a-(used&mask))&mask,slot=(size+mask)&~mask;
      const admitted=pad<=remain&&slot<=remain-pad;
      let start=used;
      while(start%a!==0)start++;
      let end=start+size;
      while(end%a!==0)end++;
      if(admitted!==(end<=budget))throw Error("layout mismatch");
      if(admitted&&(start<used||start%a!==0||end>budget))throw Error("layout invariant");
      if(slot<=remain&&!admitted)oldFalseAdmission++;
      cases++;
    }
  }
}
if(cases!==8386560||oldFalseAdmission===0)throw Error("inventory mismatch");
console.log(JSON.stringify({cases,oldFalseAdmission,mismatches:0}));
