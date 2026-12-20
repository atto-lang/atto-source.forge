"""Check semantic diagnostics and real x86-64 execution of typed scalar transitions."""
import subprocess
import sys
import tempfile
from pathlib import Path

template = Path(__file__).with_name("consume.atto").read_text(encoding="utf-8")
cancel = template[:template.index("    const paid")] + """    const cancelled = Order.Cancelled(take! pending, tracking);
    return cancelled.reason;
}
"""
positive = [
    (template,1),
    (template.replace("return shipped.receipt","return shipped.tracking"),2),
    (cancel,2),
    (template.replace("int receipt; int tracking;", "int cart; int receipt; int tracking;")
             .replace("return shipped.receipt","return shipped.cart"),0),
    (template.replace("take! paid","take!\n paid"),1),
]
negative = [
    ("take! pending","rt take pending","USE_TAKE_BANG"),
    ("take! pending","pending","MISSING_TAKE"),
    ("take! pending","take ! pending","TAKE_SYNTAX"),
    ("take! pending","take!pending","TAKE_SYNTAX"),
    ("take! pending","take!= pending","TAKE_SYNTAX"),
    ("take! paid","take! pending","MOVED"),
    ("take! paid","take! absent","UNKNOWN_OWNER"),
    ("shipped.receipt","paid.receipt","MOVED"),
    ("shipped.receipt","shipped.cart","FIELD_ACCESS"),
    ("Order.Paid(","Order.Shipped(","ILLEGAL_EDGE"),
    ("Order.Shipped(","Order.Cancelled(","ILLEGAL_EDGE"),
    ("Order.Pending(","Order.Paid(","INITIAL_ONLY"),
    ("Order.Paid(","Other.Paid(","MACHINE"),
    ("Order.Paid(","Order.Fake(","UNKNOWN_STATE"),
    ("pending, receipt","pending","PAYLOAD_ARITY"),
    ("pending, receipt","pending, cart, receipt","PAYLOAD_ARITY"),
    ("pending, receipt","pending, pending","PAYLOAD_TYPE"),
    ("int cart;","Cart cart;","FIELD_TYPE"),
    ("const paid","const pending","DUPLICATE_BINDING"),
    ("const shipped = Order.Shipped(take! paid, tracking);\n    return shipped.receipt;",
     "return paid.receipt;","UNRESOLVED_OWNER"),
    ("return shipped.receipt;", "const again = Order.Cancelled(take! shipped, cart); return again.reason;", "ILLEGAL_EDGE"),
]
inputs = [(17,42,99),(-9,0,1),(2**63-1,-2**63,-100)]
def require(ok,reason):
    if not ok:
        raise RuntimeError(reason)

def main(compiler,root):
    src = root/"test.atto"
    def call(*args):
        return subprocess.run([compiler,*args],capture_output=True,timeout=10)
    emit = ("emit-machine-asm-v1","x86_64",src)
    run = ("run-machine-v1",src)
    driver = root/"driver.c"
    driver.write_text("""#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
extern int64_t oresforge_entry(int64_t,int64_t,int64_t);
int main(int n,char** v){
 if(n!=4)return 2;
 printf("%" PRId64 "\\n",oresforge_entry(strtoll(v[1],0,10),strtoll(v[2],0,10),strtoll(v[3],0,10)));
}
""")
    for source,slot in positive:
        src.write_text(source)
        r=call(*emit)
        require(r.returncode==0 and not r.stderr and r.stdout,r.stderr)
        asm=root/"guest.s"
        asm.write_bytes(r.stdout)
        exe=root/"guest"
        subprocess.run(["cc",driver,asm,"-o",exe],check=True,timeout=15)
        for values in inputs:
            args=list(map(str,values))
            for result in (call(*run,*args),subprocess.run([exe,*args],capture_output=True,timeout=5)):
                require((result.returncode,result.stdout,result.stderr)==(0,f"{values[slot]}\n".encode(),b""),result)
    for old,new,code in negative:
        require(old in template,old)
        src.write_text(template.replace(old,new,1))
        for args in (emit,(*run,"1","2","3")):
            r=call(*args)
            require(r.returncode==1 and not r.stdout and
                    ("E_SM_"+code+" at byte ").encode() in r.stderr,(code,r))
    print(f"{len(positive)*len(inputs)} interpreter/native pairs, {len(negative)} semantic negatives on both paths")

if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        main(str(Path(sys.argv[1]).resolve(strict=True)),Path(tmp))
