import pathlib, subprocess, sys, tempfile
def main():
    exe=str(pathlib.Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        path=pathlib.Path(tmp)/"main.atto"
        for mode in ("run","ir","emit-asm"):
            cmd=[exe,mode]+(["x86_64"] if mode=="emit-asm" else [])+[str(path)]
            for param in ("tuple (int,int) v","(int,int) v","structural (int,int) v","structural (int,int?) v"):
                path.write_text("fnc helper("+param+"):int{return 42;} fnc main():int{return 42;}")
                p=subprocess.run(cmd,capture_output=True,text=True,timeout=15)
                if p.returncode!=1 or p.stdout or "tuple-v2 parameter requires typed ownership/ABI lowering" not in p.stderr:
                    raise RuntimeError((mode,param,p.returncode,p.stdout,p.stderr))
            path.write_text("fnc main():int{return Tuple.of(1,42)[1];}")
            p=subprocess.run(cmd,capture_output=True,text=True,timeout=15)
            if p.returncode or p.stderr or not p.stdout or (mode=="run" and p.stdout.strip()!="42"):
                raise RuntimeError((mode,p.returncode,p.stdout,p.stderr))
    print("PASS 12 structural parameter ABI denials; 3 closed tuple projection controls")
if __name__=="__main__":main()
