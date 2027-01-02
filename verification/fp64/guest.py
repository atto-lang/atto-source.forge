"""Assemble and execute actual Forge FP64 output. Do not model the guest."""
import ctypes as C
from pathlib import Path
import subprocess
import sys
import tempfile

compiler, batch = map(Path.resolve, map(Path, sys.argv[1:3]))
cc = sys.argv[3]
compiled = rejected = probes = calls = bounds = 0


def emit(path, refusal=None, arch='x86_64'):
    proc = subprocess.run([compiler, 'emit-bounded-fp64-asm-v1', arch, path],
                          capture_output=True, timeout=20, text=True)
    if refusal:
        if proc.returncode != 1 or proc.stdout or refusal + ':' not in proc.stderr:
            raise RuntimeError((path, refusal, proc.returncode, proc.stderr))
        return
    if proc.returncode != 0 or not proc.stdout:
        raise RuntimeError((path, proc.stderr))
    asm = work/'guest.s'
    asm.write_text(proc.stdout)
    image = work/f'guest{compiled}.so'
    subprocess.run([cc, '-shared', '-nostdlib', '-Wl,-z,defs', asm, '-o', image],
                   check=True, timeout=20)
    return C.CDLL(str(image))


def main_value(lib):
    entry = lib.atto_fp64_main
    entry.argtypes = []
    entry.restype = C.c_int64
    return entry()


def probe(lib, index, expected):
    entry = lib.atto_fp64_probe
    entry.argtypes = [C.c_int64, C.POINTER(C.c_int64)]
    entry.restype = C.c_int64
    status = C.c_int64(-1)
    result = entry(index, C.byref(status))
    if (status.value, result) != expected:
        raise AssertionError((index, status.value, result, expected))


with tempfile.TemporaryDirectory() as temp:
    work = Path(temp)
    for line in (batch/'cases.tsv').read_text().splitlines():
        name, result, *pairs = line.split('\t')
        if Path(name).name != name or not name.endswith('.atto'):
            raise ValueError(name)
        if result.startswith('E_'):
            emit(batch/name, result)
            rejected += 1
            continue
        lib = emit(batch/name)
        compiled += 1
        if result != 'probe':
            value = main_value(lib)
            if value != int(result):
                raise AssertionError((name, value, result))
            continue
        probes += 1
        for pair in pairs:
            idx, want = pair.split(':')
            probe(lib, int(idx), (1, 0) if want == 'bounds' else (0, int(want)))
            calls += 1
            bounds += want == 'bounds'
    totals = compiled, rejected, probes, calls, bounds
    if totals != (142, 16, 18, 981, 90):
        raise RuntimeError(totals)

    extra = work/'extra.atto'
    head = 'pub fnc probe(int i): int { val Array<float> b = [2.0]; '
    tail = ' return 42; }'
    for stmt in ['do if b[0] eq 2.0 do return 7; fi', 'if b[0] eq 2.0 then return 7; fi',
                 'if b[0] eq 2.0 { return 7; fi', 'b[0] = other[0];', 'b[i] = b[0]; } fnc leak() {']:
        extra.write_text(head + stmt + tail)
        emit(extra, 'E_LAYOUT_SYNTAX' if 'other' not in stmt else 'E_LAYOUT_TYPE')
    extra.write_text(head + 'if b[0] eq 2.0 do return -7; fi b[i] = 1.0;' + tail)
    emit(extra, 'E_UNSUPPORTED', 'aarch64')
    probe(emit(extra), -1, (0, -7))
    compiled += 1
    # Infinity minus infinity produces NaN. Equality must skip and inequality must fire.
    extra.write_text(head + 'b[0] = b[0] * b[0];' * 10 + 'b[0] = b[0] - b[0];'
                     'if b[0] eq b[0] do return 7; fi if b[0] neq b[0] do return 9; fi' + tail)
    probe(emit(extra), 0, (0, 9))
    print('FP64_FORGE_PASS', cc, 'programs=142 rejections=16 probes=18 calls=981 bounds=90 controls=8')
