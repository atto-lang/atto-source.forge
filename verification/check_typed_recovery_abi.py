"""Execute real native scalar entry and compare with an independent integer oracle."""
import ctypes as C
import itertools
import sys

lo, hi = -(1 << 63), (1 << 63) - 1
edge = [lo, lo + 1, -3037000500, -3037000499, -2, -1, 0, 1, 2,
        3037000499, 3037000500, hi - 1, hi]
sentinels = [lo, 73, hi]


def require(condition, detail):
    if not condition:
        raise AssertionError(detail)


def main():
    require(len(sys.argv) == 2, "expected native module")
    library = C.CDLL(sys.argv[1])
    entry = library.checked_entry
    entry.argtypes = [C.c_int64] * 4 + [C.POINTER(C.c_int64)]
    entry.restype = C.c_int32
    counts = [[0] * 4 for _ in range(2)]
    calls = 0
    for a, b, c, d, prior in itertools.product(edge, edge, edge, edge, sentinels):
        product = a * b
        inner = int(not lo <= product <= hi)
        total = (73 if inner else product) + c
        value, status, route = prior, 0, 0
        if not lo <= total <= hi:
            value, route = -91, 1
        elif d == 0:
            status, route = 2, 2
        else:
            # Python // floors; Atto division truncates toward zero.
            q = abs(total) // abs(d)
            if (total < 0) != (d < 0):
                q = -q
            if not lo <= q <= hi:
                value, route = -91, 3
            else:
                value = q
        slots = (C.c_int64 * 3)(-123456789, prior, 987654321)
        output = C.cast(C.byref(slots, 8), C.POINTER(C.c_int64))
        actual = entry(a, b, c, d, output)
        require((actual, slots[1]) == (status, value),
                (a, b, c, d, prior, actual, slots[1], status, value))
        require(slots[0] == -123456789 and slots[2] == 987654321, "output canary modified")
        counts[inner][route] += 1
        calls += 1
    require(counts == [[38811, 8034, 3243, 105], [27720, 5460, 2310, 0]], counts)
    require(calls == 85683, calls)
    print("FORGE_ABI_RECOVERY_PASS calls=85683 inner_ok=38811,8034,3243,105 inner_caught=27720,5460,2310,0")


if __name__ == "__main__":
    main()
