# A conditional, early return or loop switches scalar code to on-demand
# evaluation. Every operator must give the same result there as in plain code.
foreach(var SCALAR CXX ROOT OUT_DIR)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "missing ${var}")
  endif()
endforeach()
file(REMOVE_RECURSE "${OUT_DIR}")
file(MAKE_DIRECTORY "${OUT_DIR}")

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

# % & | ^^ ~ <<< ashr >>> give -1 1 -5 -6 -4 12 -4 15, each in its own digits.
set(a "val int a = -7; val int b = 3;")
set(all "(a % b) + (a & b) * 100 + (a | b) * 10000 + (a ^^ b) * 1000000 + (~b) * 100000000 + (b <<< 2) * 10000000000 + (a ashr 1) * 1000000000000 + (a >>> 60) * 100000000000000")
set(want 1496119593950099)
prints(${want} "pub fnc main(): int { ${a} return ${all}; }")
prints(${want} "pub fnc main(): int { ${a} val int z = true ? 0 : 1; return z + ${all}; }")
prints(${want} "pub fnc main(): int { ${a} if b eq 4 then return 0; fi return ${all}; }")
# Failures keep their own error, and only when the operator is reached.
prints(E_DIVZERO "pub fnc main(): int { ${a} return true ? a % 0 : 1; }")
prints(E_SHIFT_DISTANCE "pub fnc main(): int { ${a} return true ? a <<< 64 : 1; }")
prints(5 "pub fnc main(): int { ${a} return true ? 5 : (a % 0) + (a >>> 64); }")
