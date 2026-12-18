// Abstract finite host retirement protocol; not a C weak-memory proof.
// A released loan does not establish that its external caller has joined.
// Replay with node formal/ActorHeapRetirementFenceV1.mjs.
function verify_retirement() {
  const ALL=7, start={turn:true,retired:false,released:0,joined:0,sentinel:true,freed:false};
  const assert=(x,m)=>{if(!x)throw Error(m)};
  const key=s=>JSON.stringify(s);
  const actions=["leave","retire","release_sentinel","destroy",...Array.from({length:3},(_,i)=>"release"+i),...Array.from({length:3},(_,i)=>"join"+i)];
  function step(s,a,mutant) {
    if(s.freed)return null;
    const t={...s};
    if(a==="leave"){if(!s.turn)return null;t.turn=false;}
    else if(a==="retire"){if(s.retired)return null;t.retired=true;}
    else if(a==="release_sentinel"){if(!s.sentinel||s.turn||(mutant!=="early_sentinel"&&s.joined!==ALL))return null;t.sentinel=false;}
    else if(a==="destroy"){
      if((!s.retired&&mutant!=="ignore_retired")||s.turn||((s.sentinel||s.released!==ALL)&&mutant!=="ignore_loans"))return null;
      t.freed=true;
    } else {
      const bit=1<<Number(a.slice(-1));
      if(a.startsWith("release")){if(s.turn||(s.released&bit))return null;t.released|=bit;}
      else if(a.startsWith("join")){if(!(s.released&bit)||(s.joined&bit))return null;t.joined|=bit;}
      else throw Error("unknown action");
    }
    return t;
  }
  function explore(mutant=""){
    const queue=[{state:start,trace:[]}],seen=new Set([key(start)]);let edges=0,denied=0,terminal=0,retiredWhileActive=0,releasedNotJoined=0;
    for(let k=0;k<queue.length;k++){
      const {state:s,trace}=queue[k];
      assert((s.joined&~s.released)===0,"joined before release");
      if(s.retired&&s.turn)retiredWhileActive++;
      if(s.released!==s.joined)releasedNotJoined++;
      if(s.freed){terminal++;assert(s.retired&&!s.turn&&!s.sentinel&&s.released===ALL&&s.joined===ALL,"unsafe free: "+trace.join(" -> "));}
      for(const a of actions){
        const t=step(s,a,mutant);
        if(!t){denied++;continue;}
        edges++;
        const id=key(t);
        if(!seen.has(id)){seen.add(id);queue.push({state:t,trace:[...trace,a]});}
      }
    }
    assert(terminal>0&&retiredWhileActive>0&&releasedNotJoined>0,"vacuous exploration");
    return {states:seen.size,edges,denied,terminal,retiredWhileActive,releasedNotJoined};
  }
  const baseline=explore(),mutations=[];
  for(const m of ["early_sentinel","ignore_loans","ignore_retired"]){
    let caught=false;try{explore(m);}catch(e){if(!String(e.message).startsWith("unsafe free:"))throw e;caught=true;mutations.push({mutation:m,witness:e.message});}
    assert(caught,"surviving mutation "+m);
  }
  return {...baseline,mutations,scope:"three external callers; atomic abstract lifecycle; assumes trusted join/fence, no stale raw pointer entry and no unconditional liveness"};
}
console.log(JSON.stringify(verify_retirement()));
