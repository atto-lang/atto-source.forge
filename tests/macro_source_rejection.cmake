# Forge has no macro expander. Every source mode must refuse a program that
# declares or calls a macro: no result, IR or assembly on stdout, exit code 1,
# and a reason on stderr. Each mode first runs the same program without the
# macro, so a mode that refuses everything cannot pass this test.
if(NOT DEFINED FORGE OR NOT DEFINED ROOT OR NOT DEFINED OUT_DIR)
  message(FATAL_ERROR "FORGE, ROOT and OUT_DIR are required")
endif()
file(MAKE_DIRECTORY "${OUT_DIR}")

set(identity "define macro identity(Syntax<Expr> value) -> Syntax<Expr> { return value; }\n")
set(literal "define pub macro literal(Const<int> value) -> Syntax<Expr> { return quote(value); }\n")
set(twice "pub define macro twice(Syntax<Expr> value) -> Syntax<Expr> { return quote(unquote(value) + unquote(value)); }\n")
set(main "pub fnc main():int{return 42;}\n")

set(scalar_cases)
macro(scalar_case name)
  file(WRITE "${OUT_DIR}/${name}.atto" "${ARGN}")
  list(APPEND scalar_cases "${name}")
endmacro()
file(WRITE "${OUT_DIR}/scalar_control.atto" "${main}")
# A declaration that is never used must not be skipped.
scalar_case(declare_identity "${identity}${main}")
scalar_case(declare_literal "${literal}${main}")
scalar_case(declare_twice "${twice}${main}")
scalar_case(declare_after_main "${main}${identity}")
# A call must not be dropped or read as an ordinary call.
scalar_case(call_expression "pub fnc main():int{return identity!(syntax expr 42);}\n")
scalar_case(call_constant "pub fnc main():int{return literal!(const 42);}\n")
scalar_case(call_undeclared "pub fnc main():int{return absent!(syntax expr 42);}\n")
scalar_case(call_plain_argument "pub fnc main():int{return identity!(42);}\n")
scalar_case(call_in_unused_function
  "pub fnc helper():int{return identity!(syntax expr 42);}\n${main}")
scalar_case(declare_and_call
  "${identity}pub fnc main():int{return identity!(syntax expr 42);}\n")

# Reuse an actor program that Forge already accepts, then add a declaration.
file(READ "${ROOT}/verification/fixtures/actor_main_recursion.atto" actor)
file(WRITE "${OUT_DIR}/actor_control.atto" "${actor}")
file(WRITE "${OUT_DIR}/actor_declare_before.atto" "${identity}${actor}")
file(WRITE "${OUT_DIR}/actor_declare_after.atto" "${actor}\n${identity}")

# The 60 s limit per command is long because macOS scans a newly built program
# the first time it starts, which can take over 10 s on a busy computer.
set(checked 0)
function(check_mode mode control)
  separate_arguments(arguments UNIX_COMMAND "${mode}")
  execute_process(COMMAND "${FORGE}" ${arguments} "${OUT_DIR}/${control}.atto"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "${mode}: program without a macro failed: exit=${rc}, stderr=[${err}]")
  endif()
  # "check" prints nothing on success; every other mode prints its result.
  if(NOT "${mode}" STREQUAL "check" AND "${out}" STREQUAL "")
    message(FATAL_ERROR "${mode}: program without a macro printed no result")
  endif()
  foreach(case IN LISTS ARGN)
    execute_process(COMMAND "${FORGE}" ${arguments} "${OUT_DIR}/${case}.atto"
      RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 60)
    # A crash or a timeout gives a text result, so it does not count as a refusal.
    if(NOT "${rc}" STREQUAL "1")
      message(FATAL_ERROR "${mode} ${case}: expected exit=1, got ${rc}, stdout=[${out}]")
    endif()
    if(NOT "${out}" STREQUAL "")
      message(FATAL_ERROR "${mode} ${case}: refused source still printed [${out}]")
    endif()
    if("${err}" STREQUAL "")
      message(FATAL_ERROR "${mode} ${case}: refused source gave no reason")
    endif()
    math(EXPR checked "${checked}+1")
  endforeach()
  set(checked "${checked}" PARENT_SCOPE)
endfunction()

foreach(mode IN ITEMS
    "check" "run" "ir" "emit-asm x86_64" "emit-asm aarch64"
    "run-runtime" "ir-runtime" "emit-runtime-asm x86_64"
    "run-calls" "emit-call-asm x86_64" "emit-stack-guarded-call-asm-v1 x86_64")
  check_mode("${mode}" scalar_control ${scalar_cases})
endforeach()
foreach(mode IN ITEMS "actor-ir" "run-actor-main")
  check_mode("${mode}" actor_control actor_declare_before actor_declare_after)
endforeach()

if(NOT checked EQUAL 114)
  message(FATAL_ERROR "expected 114 refusals, checked ${checked}")
endif()
message(STATUS "macro source rejection: ${checked} refusals checked in 13 modes")
