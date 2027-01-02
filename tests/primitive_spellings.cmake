# Import-free primitive spellings: each spelling must yield the same artifact as
# the canonical one, and must never bind as a user name. Runs both frontends.
foreach(var FORGE SCALAR OUT_DIR)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "missing ${var}")
  endif()
endforeach()
file(REMOVE_RECURSE "${OUT_DIR}")
file(MAKE_DIRECTORY "${OUT_DIR}")

# compile(<mode> <source> <rc-var> <artifact-var>)
function(compile mode source rc_var artifact_var)
  file(WRITE "${OUT_DIR}/case.atto" "${source}")
  file(REMOVE "${OUT_DIR}/case.cpp")
  set(artifact "")
  if(mode STREQUAL "scalar")
    execute_process(COMMAND "${SCALAR}" "${OUT_DIR}/case.atto" -o "${OUT_DIR}/case.cpp"
      RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET TIMEOUT 30)
    if(EXISTS "${OUT_DIR}/case.cpp")
      file(READ "${OUT_DIR}/case.cpp" artifact)
    endif()
  else()
    separate_arguments(args UNIX_COMMAND "${mode}")
    execute_process(COMMAND "${FORGE}" ${args} "${OUT_DIR}/case.atto"
      RESULT_VARIABLE rc OUTPUT_VARIABLE artifact ERROR_QUIET TIMEOUT 30)
  endif()
  set(${rc_var} "${rc}" PARENT_SCOPE)
  set(${artifact_var} "${artifact}" PARENT_SCOPE)
endfunction()

# Replace @T@ with every spelling and require identical, nonempty artifacts.
function(same_artifact mode template)
  list(GET ARGN 0 canonical)
  string(REPLACE "@T@" "${canonical}" source "${template}")
  compile("${mode}" "${source}" want_rc want)
  if(NOT want_rc STREQUAL "0" OR want STREQUAL "")
    message(FATAL_ERROR "${mode}/${canonical}: canonical program rejected: ${want_rc}")
  endif()
  foreach(spelling IN LISTS ARGN)
    string(REPLACE "@T@" "${spelling}" source "${template}")
    compile("${mode}" "${source}" rc got)
    if(NOT rc STREQUAL "0" OR NOT got STREQUAL want)
      message(FATAL_ERROR "${mode}/${spelling}: differs from ${canonical} (rc=${rc})")
    endif()
  endforeach()
endfunction()

function(rejected mode source)
  compile("${mode}" "${source}" rc artifact)
  if(NOT rc MATCHES "^[12]$" OR NOT artifact STREQUAL "")
    message(FATAL_ERROR "${mode}: accepted or crashed (rc=${rc}): ${source}")
  endif()
endfunction()

same_artifact(scalar "pub fnc main(): @T@ { val @T@ a = 40; val b: @T@ = a + 2; return b as @T@; }" int i64 int64)
same_artifact(scalar "fnc add(@T@ a, @T@ b): @T@ { return a + b; } pub fnc main(): @T@ { return add(40, 2); }" int i64 int64)
same_artifact(scalar "pub fnc main(): int { val @T@ a = 2147483647; return 42; }" i32 int32)
same_artifact(scalar "pub fnc main(): int { val @T@ a = true; return 42; }" bool boolean)
foreach(mode "ir-runtime" "emit-call-asm x86_64")
  same_artifact("${mode}" "fnc add(@T@ a, @T@ b): @T@ { return a + b; } pub fnc main(): @T@ { return add(40, 2); }" int i64 int64)
endforeach()
same_artifact("emit-call-asm x86_64" "fnc pick(@T@ a): int { return if a then 1 else 2 fi; } pub fnc main(): int { return pick(true); }" bool boolean)
same_artifact("emit-checked-i32-asm-v1 x86_64" "pub fnc main(@T@ x): @T@ { const @T@ y = x; return y; }" i32 int32)

# int32 keeps its 32-bit range; primitives take no type arguments; case matters.
foreach(source
    "pub fnc main(): int { val int32 a = 2147483648; return 1; }"
    "pub fnc main(): int { val int32 a = -2147483649; return 1; }"
    "pub fnc main(): int { val boolean a = 1; return 1; }"
    "pub fnc main(): int { val int64<int> a = 1; return 1; }"
    "pub fnc main(): Int64 { return 1; }"
    "pub fnc main(): int { val uint8 a = 1; return 1; }")
  rejected(scalar "${source}")
endforeach()
foreach(word int8 int16 int32 int64 uint8 uint16 uint32 uint64 uint i8 i16 i32 i64 u8 u16 u32 u64 boolean)
  rejected(scalar "pub fnc main(): int { val int ${word} = 1; return 1; }")
  foreach(mode "ir-runtime" "emit-call-asm x86_64")
    rejected("${mode}" "fnc id(int ${word}): int { return 1; } pub fnc main(): int { return id(1); }")
    rejected("${mode}" "fnc ${word}(int a): int { return a; } pub fnc main(): int { return 1; }")
  endforeach()
endforeach()
