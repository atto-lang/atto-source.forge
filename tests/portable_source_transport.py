import json,pathlib,subprocess,sys,tempfile
compiler=pathlib.Path(sys.argv[1]).resolve(strict=True)
valid=b'pub fnc main(): int { return 42; }'
invalid=b'pub fnc main(): int { return missing; }'
with tempfile.TemporaryDirectory() as tmp:
    root=pathlib.Path(tmp)
    def run(file,source,exit,code=None):
        path=root/file
        path.write_bytes(source)
        before=sorted(p.name for p in root.iterdir())
        r=subprocess.run([str(compiler),'--diagnostic-format=jsonl','--check',file],cwd=root,capture_output=True,timeout=10)
        assert r.returncode==exit,(file,source,r.returncode,r.stderr)
        assert not r.stdout
        if exit==0: assert not r.stderr
        else:
            assert r.stderr.count(b'\n')==1
            assert json.loads(r.stderr)['code']==code
        assert path.read_bytes()==source
        assert sorted(p.name for p in root.iterdir())==before
    for prefix in [b'\xef\xbb\xbf',b'// \x00\n',b'// \xff\n',b'// \xc0\x80\n',b'// \xed\xa0\x80\n',b'// \xf4\x90\x80\x80\n',b'// \xe2\x82\n']:
        for src in [valid,invalid]:
            run('bad.atto',prefix+src,2,'ATTO-E-IO')
    for prefix in [b'', '// é 😀\r\n'.encode(), '// \U0010ffff\n'.encode()]:
        run('valid.atto',prefix+valid,0)
        run('invalid.atto',prefix+invalid,1,'ATTO-E-NAME-UNRESOLVED')
    run('a'*128+'.atto',valid,0)
    run('a'*129+'.atto',valid,2,'ATTO-E-IO')
print('PORTABLE_FORGE_SOURCE_TRANSPORT_PASS 22')
