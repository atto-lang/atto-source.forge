# Experimental wide scalar source profile

Run `oresforge emit-checked-wide-c-v1 example.atto > example.c` and compile
the generated C11 file with the repository's `include` directory on the
header search path. This command has its own restricted grammar.

```atto
pub fnc main(i128 a, i128 b): i128 {
    return Integer.rem(a + b * a, b);
}
```

The two parameters must be named `a` and `b`. Choose a single type from
`i128`, `u128`, `i256` and `u256` for both parameters and the result.
Use one return expression with at least one operation. The profile accepts
parentheses, addition, subtraction, multiplication, and named whole-number
division and remainder: `Integer.div_trunc(x, y)` and `Integer.rem(x, y)`.
`/` is refused with `E_INT_DIVISION`, because `/` on two integers gives a
`double`. Multiplication binds tighter than addition and subtraction. Binary operators at equal precedence associate to the left.
The compiler rejects sources over 4,096 bytes, nesting deeper than 32
and more than 32 operations. There are no implicit conversions.

The generated function is `atto_wide_eval(out, a, b)`. Each pointer names
four or eight uint32_t words, least significant word first. The header
`atto/checked_wide.h` defines the internal status codes. Exact destination
aliasing is supported. Failure leaves the destination unchanged. The API
does not implement typed guest exception handling or a transport encoding.

Set `ATTO_WIDE_COMPILER` to the built compiler path when running
`verification/checked_wide.py` and `verification/checked_wide_cross.py`
to test generated source. Without that variable the same vectors test the
typed IR emitter directly.
