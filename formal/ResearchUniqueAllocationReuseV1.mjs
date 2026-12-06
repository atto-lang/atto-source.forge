// Research draft: Explore allocation reuse eligibility with uniqueness and region fences
// Perceus-inspired reuse eligibility; only abstract acyclic nodes, no claim of garbage freedom or runtime integration.
// Host-only finite oracle; NOT guest/compiler/runtime evidence or a general proof.
// Run: node formal/ResearchUniqueAllocationReuseV1.mjs
// Wave 2: stronger finite model and regression assertions; not guest evidence.
(function suite(){
 const check=(x,m)=>{if(!x)throw Error(m)};
 const natural=n=>Number.isSafeInteger(n)&&n>=0;
 const alignment=n=>natural(n)&&n>0&&(BigInt(n)&(BigInt(n)-1n))===0n;
 const reusable=(x,d)=>x.refs===1&&x.loans===0&&x.region!==null&&x.region===d.region&&x.epoch===d.epoch&&natural(x.epoch)&&natural(x.size)&&natural(d.size)&&x.size>=d.size&&alignment(x.align)&&alignment(d.align)&&x.align%d.align===0&&x.finalizer===false&&x.pinned===false&&x.live===true;
 const x={refs:1,loans:0,region:"a",epoch:2,size:32,align:8,finalizer:false,pinned:false,live:true},d={region:"a",epoch:2,size:16,align:8};
 check(reusable(x,d),"eligible");
 for(const mut of [{refs:2},{loans:1},{region:"b"},{epoch:1},{size:8},{align:4},{finalizer:true},{pinned:true},{live:false},{size:Infinity},{align:0},{finalizer:undefined}])check(!reusable({...x,...mut},d),"reject "+JSON.stringify(mut));
 check(!reusable(x,{...d,align:6}),"nonpower alignment");check(!reusable(x,{...d,size:-1}),"negative size");check(!reusable({...x,region:null},{...d,region:null}),"unknown region");
})();
console.log("host model assertions passed");
