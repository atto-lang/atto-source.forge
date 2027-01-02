# int and i32 never become each other without a written conversion
# (atto-spec decisions/2027-01-01-integer-conversions.md).
foreach(var SCALAR CXX ROOT OUT_DIR)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "missing ${var}")
  endif()
endforeach()
file(REMOVE_RECURSE "${OUT_DIR}")
file(MAKE_DIRECTORY "${OUT_DIR}")

function(rejects code source)
  file(WRITE "${OUT_DIR}/case.atto" "${source}")
  file(REMOVE "${OUT_DIR}/case.cpp")
  execute_process(COMMAND "${SCALAR}" "${OUT_DIR}/case.atto" -o "${OUT_DIR}/case.cpp"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
  if(rc STREQUAL "0" OR NOT "${out}${err}" MATCHES "${code}" OR EXISTS "${OUT_DIR}/case.cpp")
    message(FATAL_ERROR "want ${code}, got ${rc} ${out}${err}: ${source}")
  endif()
endfunction()

function(prints want source)
  file(WRITE "${OUT_DIR}/case.atto" "${source}")
  execute_process(COMMAND "${SCALAR}" "${OUT_DIR}/case.atto" -o "${OUT_DIR}/case.cpp"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
  if(NOT rc STREQUAL "0")
    message(FATAL_ERROR "rejected: ${out}${err}: ${source}")
  endif()
  execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror "-I${ROOT}/include"
    "${OUT_DIR}/case.cpp" -o "${OUT_DIR}/case" RESULT_VARIABLE rc ERROR_VARIABLE err)
  if(NOT rc STREQUAL "0")
    message(FATAL_ERROR "generated C++ failed: ${err}")
  endif()
  execute_process(COMMAND "${OUT_DIR}/case" OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
  if(NOT "${out}${err}" STREQUAL "${want}\n")
    message(FATAL_ERROR "want ${want}, got ${out}${err}: ${source}")
  endif()
endfunction()

set(m "pub fnc main(): int { val i32 a = 7; val int c = 9;")
foreach(body
    "val int b = a; return b;" "return a;" "return a + 1;" "return -a;" "return a & 3;"
    "val int b = c + a;" "return a < c ? 1 : 2;" "return true ? a : c;" "return true ? a : 1;"
    "val b = a; return b;")
  rejects(E_IMPLICIT_WIDENING "${m} ${body} }")
endforeach()
rejects(E_IMPLICIT_WIDENING "fnc f(int x): int { return x; } ${m} return f(a); }")
rejects(E_IMPLICIT_WIDENING "fnc f(i32 x): int { return x; } ${m} return f(a); }")

# Every cast spelling, and a cast argument: 16 + 16 + 7.
prints(39 "fnc f(int x): int { return x; } ${m} val int p = (a as int) + c; val int q = (<int>a) + c; return p + q + f(a::<int>); }")
# i32 stays i32 through literals, bitwise operators and arms: 10 + 3 + 7 = 20.
prints(20 "${m} val i32 t = a + (1 + 2); val i32 u = a & 3; val i32 v = true ? a : 1; return (t + u + v) as int; }")
# The conversion does not retype `x`: its own arithmetic stays 32-bit.
prints(E_I32_OVERFLOW "pub fnc main(): int { val i32 x = 2147483647; val int w = x as int; val y = x + 1; return w; }")

# The other direction, also when the value is known to fit.
foreach(body
    "val i32 b = c; return 1;" "val i32 b = c + 1; return 1;" "val i32 b = true ? c : 1; return 1;"
    "val i32 b = a as int; return 1;" "val k = 3; val i32 b = k; return 1;")
  rejects(E_IMPLICIT_NARROWING "${m} ${body} }")
endforeach()
rejects(E_IMPLICIT_NARROWING "fnc f(i32 x): int { return x as int; } ${m} return f(c); }")
rejects(E_IMPLICIT_NARROWING "fnc f(int x): i32 { return x; } ${m} return f(1) as int; }")

# Every cast spelling: 9 + 9 + 9 + 7 = 34. Casting an i32 to i32 changes nothing.
prints(34 "fnc f(i32 x): int { return x as int; } ${m} val i32 p = c as i32; val i32 q = <i32>c; return f(p + q) + f(c::<i32>) + f(a as i32); }")
prints(16 "${m} return (a + (c as i32)) as int; }")
prints(8 "fnc f(int x): i32 { return x as i32; } ${m} return f(8) as int; }")
# Both edges fit, and one past each edge fails when it runs.
foreach(edge 2147483647 -2147483648)
  prints(${edge} "pub fnc main(): int { val int w = ${edge}; val i32 n = w as i32; return n as int; }")
endforeach()
foreach(past 2147483648 -2147483649)
  prints(E_I32_OVERFLOW "pub fnc main(): int { val int w = ${past}; val i32 n = w as i32; return 1; }")
  rejects(E_I32_RANGE "pub fnc main(): int { val i32 n = ${past} as i32; return 1; }")
endforeach()
# The conversion does not retype `w`, and an unused result is still checked.
prints(3000000000 "pub fnc main(): int { val int w = 1500000000; val i32 n = w as i32; return w + w; }")
# Literals need no conversion.
prints(-2147483648 "pub fnc main(): int { val i32 low = -2147483648; return low as int; }")
# `as?` is not supported yet and is refused.
rejects(E_REFINEMENT_CAST "${m} val b = c as? i32; return 1; }")
