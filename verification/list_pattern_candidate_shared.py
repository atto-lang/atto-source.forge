#!/usr/bin/env python3
"""Execute shared Rust source fixtures through the isolated Forge candidate."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

p=argparse.ArgumentParser()
p.add_argument("--driver",required=True,type=Path)
p.add_argument("--cxx",required=True)
a=p.parse_args()
driver=str(a.driver.resolve())
root=Path(__file__).resolve().parent.parent
manifest=json.loads((root/"fixtures/list-pattern-guest/manifest.json").read_text())
def run(args,timeout=30):
    return subprocess.run(args,capture_output=True,timeout=timeout)
with tempfile.TemporaryDirectory(prefix="forge-pattern-parity-") as d:
    tmp=Path(d)
    for item in manifest["fixtures"]:
        name=item["name"]
        source=root/"fixtures/list-pattern-guest"/(name+".atto")
        data=source.read_bytes()
        blob=hashlib.sha1(b"blob "+str(len(data)).encode()+b"\0"+data).hexdigest()
        if blob!=item["blob"]:
            raise RuntimeError((name,"fixture drift",blob))
        emitted=run([driver,str(source)])
        if emitted.returncode or emitted.stderr or b"std::array<atto::forge::i64" not in emitted.stdout:
            raise RuntimeError((name,"emission",emitted))
        cpp=tmp/(name+".cpp")
        exe=tmp/name
        cpp.write_bytes(emitted.stdout)
        built=run([a.cxx,"-std=c++20","-Wall","-Wextra","-Werror","-pedantic","-I"+str(root/"include"),str(cpp),"-o",str(exe)])
        if built.returncode:
            raise RuntimeError((name,"native build",built))
        result=run([str(exe)])
        expected=(item["exit"],item["stdout"].encode(),item["stderr"].encode())
        if (result.returncode,result.stdout,result.stderr)!=expected:
            raise RuntimeError((name,"native mismatch",result,expected))
        print("SHARED_PATTERN_GUEST_PASS",name,blob)
    print("SHARED_PATTERN_GUESTS_PASS",len(manifest["fixtures"]))
