"""Generate an independent arbitrary-precision oracle and exercise the C/C++ helper."""
import itertools
from pathlib import Path
import random
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def words(x, width):
    return [(x >> i) & 0xffffffff for i in range(0, width, 32)] + [0x13579bdf] * (8-width//32)


def vectors(random_count=512):
    rng = random.Random(143)
    for width, signed, op in itertools.product((128, 256), (0, 1), range(5)):
        low = -(1 << (width-1)) if signed else 0
        high = low + (1 << width) - 1
        edges = sorted({low, low+1, high, high-1, 0, 1, 2, 2**32-1, 2**64,
                        2**(width//2)-1, 2**(width//2)} | ({-1, -2} if signed else set()))
        pairs = list(itertools.product(edges, repeat=2))
        for i in range(random_count):
            a, b = rng.randint(low,high), rng.randint(low,high)
            if i % 2:
                b >>= width//2
                if op == 2:
                    a >>= width//2
            pairs.append((a,b))
        for x,y in pairs:
            if op < 3:
                value = (x+y, x-y, x*y)[op]
            elif y:
                q = abs(x)//abs(y) * (-1 if (x<0) != (y<0) else 1)
                value = q if op == 3 else x - q*y
            else:
                value = 0
            status = 2 if op >= 3 and not y else int(not low <= value <= high)
            yield [width//32,signed,op,status,*words(x,width),*words(y,width),
                   *words(x if status else value,width)]


def generate(tmp, count=512):
    rows = list(vectors(count))
    (tmp/'wide_vectors.h').write_text('static const uint32_t rows[][28] = {\n' +
        ''.join('{' + ','.join(map(str,v)) + '},\n' for v in rows) + '};\n')
    return len(rows)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        rows = generate(tmp)
        for cc,std in [('gcc','c11'),('g++','c++17')]:
            subprocess.run([cc,'-std='+std,'-O2','-Wall','-Wextra','-Werror','-DHOST',
                            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie',
                            '-I',tmp,'-I',ROOT/'include',ROOT/'verification/checked_wide.c',
                            '-o',tmp/'test'],check=True)
            subprocess.run([tmp/'test'],check=True)
            print(cc, rows, 'passed')
