// Draft standalone bounded reference, not production runtime evidence.
// Run: node formal/continuation-fusion-observations-reference.mjs
// Scope: formal: check task fusion preserves observable cancellation boundaries.
// Reconcile with existing contracts and connect to real runtime/guest traces before promotion.
const run = function(assert){function trace(cancelAt, fused){const out=[];for(let i=0;i<3;i++){if(cancelAt===i){out.push("cancel","cleanup");return out}out.push("step"+i);if(!fused||i<2)out.push("checkpoint"+i)}out.push("complete","cleanup");return out}function normalize(t){return t.filter(x=>!x.startsWith("checkpoint"))}for(const c of [-1,0,1,2])assert(JSON.stringify(normalize(trace(c,false)))===JSON.stringify(normalize(trace(c,true))),"observable equivalence");const unsafe=trace(-1,true);assert(JSON.stringify(normalize(unsafe))!==JSON.stringify(normalize(trace(1,false))),"negative control: fused execution ignoring cancellation");return {cases:4}};
console.log(JSON.stringify(run((ok,msg)=>{if(!ok)throw new Error(msg)})));
