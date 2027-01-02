"""Linux x86-64. Run with python3 tests/struct_parity.py ./struct_guest
../atto-platform-conformance/fixtures/virtual-construction-v1
after building the driver as documented in tests/struct_guest.cpp.
"""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

SUITES = {
    'empty-shapes': '1b50aa41d42b6918147d11c55dd2ccb123725a8e02cd733dfaaa1ac581c81d35',
    'owner-attachments': '0fa040f4dd8ef00b28292557a0313c773bcf7b66d77e1eb2546f4987ff64ebb9',
    'named-overloads': '6c4fb9f00e52b7322347efbadab8e489c51938b5957e0065bffa341a137def38',
    'option-overloads': '90b92b44b17f5f00af1b1f35134c09004c5c25fb9ccf62ef2dac68cf90e0809e',
    'generic-overloads': 'c9f64440298c42154bc3e0ed5a88e01b589abfa898658b167f32b1c9b7e74ac9',
}
ERRORS = {
    'E_DUPLICATE': ['duplicate argument', 'duplicate constructor', 'overlapping generic signature'],
    'E_ARGUMENT_LABEL': ['inconsistent labels', 'unknown label'],
    'E_TYPE': ['field owner', 'argument type', 'unknown member owner',
               'uninferable type parameter', 'binding nominal identity'],
    'E_STRUCT_INIT': ['duplicate initialization', 'missing initialization'],
    'E_ARITY': ['field count', 'missing argument'],
    'E_SYNTAX': ['positional after named'],
    'E_AMBIGUOUS': ['ambiguous overload'],
}
CODES = {reason: code for code, reasons in ERRORS.items() for reason in reasons}


def run(driver, root):
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        host = work / 'host.c'
        host.write_text('#include <stdio.h>\nextern long long oresforge_entry(void);\n'
                        'int main(void){printf("%lld\\n",oresforge_entry());}\n')
        asm = work / 'program.s'
        binary = work / 'program'
        for suite, digest in SUITES.items():
            data = (root / (suite + '-v1.json')).read_bytes()
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError('fixture digest mismatch: ' + suite)
            passed = denied = 0
            for case in json.loads(data)['cases']:
                result = subprocess.run([driver], input=case['source'], text=True,
                                        capture_output=True, timeout=10)
                if case['expect'] == 'reject':
                    code = CODES[case['reason']]
                    if (result.returncode != 1 or result.stdout
                            or not result.stderr.startswith(code + ':')):
                        raise ValueError((case['id'], code, result.stderr))
                    denied += 1
                    continue
                if case['expect'] != 'return' or result.returncode or not result.stdout:
                    raise ValueError((case['id'], result.stderr))
                asm.write_text(result.stdout)
                subprocess.run(['cc', host, asm, '-o', binary], check=True, timeout=15)
                actual = subprocess.check_output([binary], text=True, timeout=5)
                if actual != str(case['result']) + '\n':
                    raise ValueError((case['id'], actual, case['result']))
                passed += 1
            print(suite, passed, 'native results,', denied, 'diagnostics')


if __name__ == '__main__':
    run(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))
