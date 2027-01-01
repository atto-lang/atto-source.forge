"""Generate the differential harness entry points from actual Forge input."""
from pathlib import Path
import subprocess


def generate_cli(tmp, compiler):
    source = tmp / "main.atto"

    def program(ty, expr):
        return f"pub fnc main({ty} a, {ty} b): {ty} {{ return {expr}; }}"

    def emit(text, valid=True):
        source.write_text(text)
        result = subprocess.run([compiler, "emit-checked-wide-c-v1", source],
                                capture_output=True, text=True, timeout=10)
        if valid:
            if result.returncode or "atto_wide_eval" not in result.stdout:
                raise RuntimeError((text, result.stderr))
        elif (result.returncode == 0 or result.stdout or
              "E_CHECKED_WIDE_SOURCE" not in result.stderr):
            raise RuntimeError(("missing rejection", text, result))
        return result.stdout

    good = program("i128", "a+b")
    for bad in [good.replace("i128 b", "i256 b"), good.replace(": i128", ": u128"),
                good.replace("i128", "int"), good + " trailing", good + "\x00",
                good.replace(" b)", " a)"), " " * 4097 + good]:
        emit(bad, False)
    for expr in ("a%b", "a ^ b", "a+b*c", "a", "Integer.rem(a)", "a +",
                 "a" + "+b" * 33, "(" * 33 + "a+b" + ")" * 33):
        emit(program("u256", expr), False)

    # '/' on two integers gives a double, so it has no wide-integer lowering.
    source.write_text(program("u256", "a/b"))
    result = subprocess.run([compiler, "emit-checked-wide-c-v1", source],
                            capture_output=True, text=True, timeout=10)
    if result.returncode == 0 or result.stdout or "E_INT_DIVISION" not in result.stderr:
        raise RuntimeError(("missing E_INT_DIVISION", result))

    header = []
    dispatch = []
    idx = 0
    for ty in ("u128", "i128", "u256", "i256"):
        for op, expr in enumerate(("a+b", "a-b", "a*b", "Integer.div_trunc(a,b)", "Integer.rem(a,b)")):
            header.append(f"#define atto_wide_fn_0 body_{idx}\n#define atto_wide_eval eval_{idx}\n")
            header.append(emit(program(ty, expr)))
            header.append("#undef atto_wide_fn_0\n#undef atto_wide_eval\n")
            dispatch.append(f"if(n=={int(ty[1:])//32} && sign=={int(ty[0]=='i')} && op=={op}) "
                            f"return eval_{idx}(out,a,b);\n")
            idx += 1
    header.append("static enum atto_wide_status generated(uint32_t *out, const uint32_t *a,"
                  "const uint32_t *b,unsigned n,unsigned sign,unsigned op){\n")
    header.extend(dispatch)
    header.append("return ATTO_WIDE_INVALID;\n}\n")
    header.append("#define atto_wide_eval atto_wide_fn_20\n")
    header.append(emit(program("i128", "Integer.div_trunc(a+b,b)")))
    header.append("#undef atto_wide_eval\n")
    (tmp / "wide_emitted.h").write_text("".join(header))

    # Precedence, left association and operand order, independent of dispatch.
    for expr, expected in [("a+b*b", 44), ("a-b-b", 36), ("b-a", -38)]:
        c = emit(program("i128", expr))
        if f"ATTO_WIDE_{'MUL' if '*' in expr else 'SUB'}" not in c:
            raise RuntimeError(expr)
        program_c = c + """
int main(void) {
    uint32_t a[4]={40}, b[4]={2}, out[4]={0};
    if(atto_wide_eval(out,a,b)!=ATTO_WIDE_OK) return 1;
    return out[0] != (uint32_t)EXPECTED || out[1] != (uint32_t)(EXPECTED < 0 ? -1 : 0)
        || out[2] != out[1] || out[3] != out[1];
}
"""
        exe = tmp / "precedence"
        subprocess.run(["gcc", "-std=c11", "-I", Path(__file__).resolve().parents[1] / "include",
                        f"-DEXPECTED={expected}", "-x", "c", "-", "-o", exe],
                       input=program_c, text=True, check=True)
        subprocess.run([exe], check=True)
