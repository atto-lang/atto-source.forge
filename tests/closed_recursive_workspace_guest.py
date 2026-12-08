#!/usr/bin/env python3
"""Execute emitted native IR guests, not a full source compiler certification."""
import os
from pathlib import Path
import resource
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CXX = os.environ.get('CXX', 'g++')
OPT = os.environ.get('OPT', '1')
if OPT not in ('1', '2'):
    raise SystemExit('OPT must be 1 or 2')
FLAGS = ['-std=c++20', '-O' + OPT, '-g', '-UNDEBUG', '-Wall', '-Wextra',
         '-Wpedantic', '-Werror', '-fsanitize=address,undefined',
         '-fno-sanitize-recover=all', '-fno-pie', '-no-pie', '-I' + str(ROOT / 'include')]
ENV = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
CASES = {
    'closed_recursive_stage_emit': {
        'fib0': (0, '0\n', ''), 'fib1': (0, '1\n', ''), 'fib10': (0, '55\n', ''),
        'fib20': (0, '6765\n', ''), 'count1024': (0, '1024\n', ''),
        'count1025': (75, '', 'E_STACK\n'), 'wide': (0, '9223372036854775807\n', ''),
        'overflow': (70, '', 'E_OVERFLOW\n'), 'ordered': (71, '', 'E_DIVZERO\n'),
        'min': (0, '-9223372036854775808\n', '')},
    'closed_recursive_pipeline_emit': {
        'chain': (0, '42\n', ''), 'depth-reset': (0, '1024\n', ''),
        'quota': (75, '', 'E_STACK\n'), 'upstream-first': (71, '', 'E_DIVZERO\n'),
        'stage-first': (70, '', 'E_OVERFLOW\n'), 'max-stages': (0, '6\n', '')},
    'closed_recursive_workspace_emit': {
        'bindings': (0, '42\n', ''), 'deep': (0, '-42\n', ''),
        'small': (75, '', 'E_STACK\n'), 'empty': (75, '', 'E_STACK\n'),
        'reuse': (0, 'PASS\n', '')},
}


def require(ok, detail):
    if not ok:
        raise RuntimeError(detail)


def low_stack():
    _, hard = resource.getrlimit(resource.RLIMIT_STACK)
    resource.setrlimit(resource.RLIMIT_STACK, (256 * 1024, hard))


with tempfile.TemporaryDirectory(prefix='forge-recursive-workspace-') as directory:
    temp = Path(directory)
    total = 0
    for generator, cases in CASES.items():
        tool = temp / generator
        subprocess.run([CXX, *FLAGS, str(ROOT / 'tests' / (generator + '.cpp')), '-o', str(tool)],
                       check=True, timeout=120)
        if generator != 'closed_recursive_workspace_emit':
            subprocess.run([str(tool), 'invalid'], check=True, env=ENV, timeout=20)
        for name, expected in cases.items():
            source = subprocess.check_output([str(tool), name], env=ENV, timeout=20)
            require(source == subprocess.check_output([str(tool), name], env=ENV, timeout=20), name + ': nondeterministic output')
            require(b'std::vector' not in source, name + ': dynamic generated frame container')
            cpp, guest = temp / (name + '.cpp'), temp / name
            cpp.write_bytes(source)
            subprocess.run([CXX, *FLAGS, str(cpp), '-o', str(guest)], check=True, timeout=120)
            symbols = subprocess.check_output(['nm', '-C', '-u', str(guest)], text=True, timeout=20)
            require('operator new' not in symbols, name + ': C++ allocation reference')
            run = subprocess.run([str(guest)], capture_output=True, text=True, env=ENV,
                                 preexec_fn=low_stack, timeout=20)
            require((run.returncode, run.stdout, run.stderr) == expected,
                    (name, run.returncode, run.stdout, run.stderr, expected))
            total += 1
    require(total == 21, 'missing guest coverage')
    print(f'PASS recursive workspace: {total} native guests, exact output/status, no C++ new reference, 256 KiB stack')
