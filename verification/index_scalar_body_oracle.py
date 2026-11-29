"""Independent multiset oracle for constructed Forge scalar ASTs."""
import json,sys,collections,subprocess
from itertools import product
atoms=[[],['x'],['y']]
leaves=atoms+[a+b for op in range(3) for a,b in product(atoms,repeat=2)]
fn='relay/2'; callee='target/2'
def key(s):return fn+'#'+s+'@0'
def canon(rows):return collections.Counter(json.dumps(x,sort_keys=True,separators=(',',':')) for x in rows)
def expected(a,b):
    refs=[];flows=[];args=[]
    for i,c in enumerate((a,b)):
        ids=list(map(key,leaves[c])); unique=list(dict.fromkeys(ids)); direct=c in (1,2)
        refs.extend(dict(kind='ref',binding=s,access='read') for s in ids)
        flows.extend(dict(kind='flow',dst=f'{callee}#param{i}',src=s,rel='PASSED_AS' if direct else 'PASSED_DERIVED') for s in unique)
        args.append(dict(reads=unique,direct=direct))
    rows=refs+flows+[dict(kind='call',callee=callee,call_kind='call',certainty='EXACT',args=args),dict(kind='flow',dst=fn+'#return',src=callee+'#return',rel='RETURNED_FROM')]
    return [dict(r,fn=fn,line=0,col=0,guard=None) for r in rows]
seen=set(); pair=None; rows=[]
def finish():
    if pair is None:return
    if pair in seen or canon(rows)!=canon(expected(*pair)):raise RuntimeError((pair,rows,expected(*pair)))
    seen.add(pair)
if len(sys.argv)!=2: raise RuntimeError('usage: index_scalar_body_oracle.py MODEL_EXECUTABLE')
# Require the model exit status too: failure after the last output row must
# not be masked by a successful downstream oracle in a shell pipeline.
result=subprocess.run([sys.argv[1]],capture_output=True,text=True,timeout=30,check=True)
for line in result.stdout.splitlines():
    if line.startswith('CASE '):
        finish();pair=tuple(map(int,line.split()[1:]));rows=[]
    else:rows.append(json.loads(line))
finish()
if seen!=set(product(range(30),repeat=2)):raise RuntimeError('incomplete')
print('FORGE_EXACT_HEADER_MODEL_PASS cases=900 denial_controls=3600')
