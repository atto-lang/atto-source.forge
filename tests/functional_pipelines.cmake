# Real Atto source -> Forge C++ emission -> native executable.
# Not a host-language reference model or parser-only proof.
if(NOT DEFINED ROOT OR NOT DEFINED FORGE OR NOT DEFINED CXX OR NOT DEFINED OUT_DIR)
  message(FATAL_ERROR "missing required Forge functional guest inputs")
endif()
file(MAKE_DIRECTORY "${OUT_DIR}")

# Path-based symlink preflights are not a security boundary. Validate
# that the actual Forge source reader rejects a linked inode and a FIFO
# without blocking, and rejects an oversized opened regular file.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  set(valid_source "${OUT_DIR}/source-open-valid.atto")
  set(symlink_source "${OUT_DIR}/source-open-symlink.atto")
  set(fifo_source "${OUT_DIR}/source-open-fifo.atto")
  set(oversize_source "${OUT_DIR}/source-open-too-big.atto")
  file(WRITE "${valid_source}" "pub fnc main(): int -> 83;\n")
  file(REMOVE "${symlink_source}" "${fifo_source}" "${oversize_source}")
  file(CREATE_LINK "${valid_source}" "${symlink_source}" SYMBOLIC
       RESULT symlink_status)
  if(NOT "${symlink_status}" STREQUAL "0")
    message(FATAL_ERROR "Forge source descriptor test cannot create linked fixture")
  endif()
  execute_process(COMMAND mkfifo "${fifo_source}"
    RESULT_VARIABLE fifo_status)
  if(NOT "${fifo_status}" STREQUAL "0")
    message(FATAL_ERROR "Forge source descriptor test cannot create FIFO")
  endif()
  string(REPEAT "x" 16385 too_large)
  file(WRITE "${oversize_source}" "${too_large}")
  foreach(row IN ITEMS
      "source-open-symlink:E_SOURCE"
      "source-open-fifo:E_SOURCE"
      "source-open-too-big:E_SOURCE_LIMIT")
    string(REPLACE ":" ";" tokens "${row}")
    list(GET tokens 0 name)
    list(GET tokens 1 expected)
    execute_process(COMMAND "${FORGE}" --check "${OUT_DIR}/${name}.atto"
      TIMEOUT 5 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "2" OR NOT "${out}" STREQUAL "" OR
       NOT "${err}" STREQUAL "${expected}\n")
      message(FATAL_ERROR
        "Forge source open must fail closed: ${name} exit=${rc} stderr=${err}")
    endif()
  endforeach()
  file(REMOVE "${symlink_source}" "${fifo_source}" "${oversize_source}"
       "${valid_source}")
endif()

# Exact source-fixture Git blobs copied from atto-spec#121. A drifted
# fixture must fail before C++ emission, even if the output looks correct.
function(assert_pinned_blob file expected)
  set(source "${ROOT}/fixtures/functional-pipelines-v1/${file}.atto")
  execute_process(COMMAND git hash-object "${source}"
    WORKING_DIRECTORY "${ROOT}" RESULT_VARIABLE rc
    OUTPUT_VARIABLE hash ERROR_VARIABLE err OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT "${rc}" STREQUAL "0" OR NOT "${hash}" STREQUAL "${expected}")
    message(FATAL_ERROR "canonical Atto fixture blob mismatch: ${file}, observed=${hash}, error=${err}")
  endif()
endfunction()
assert_pinned_blob(block-body 4a2eab34e1ba39709198afda19a71cfce67f4030)
assert_pinned_blob(inline-arrow-body ec25b1ce607afa7d30dd5315eace12ff42f0c4d6)
assert_pinned_blob(reverse-associative e71023cd0cc258c9650167e979c45ffb5162d9f7)
assert_pinned_blob(mixed-parenthesized 0fcdce8f0b1381125d0148122441c81dfb2a0abf)
assert_pinned_blob(reject-return-type 74b2f398a72b41407039ac68cdc44b23b7ece125)
assert_pinned_blob(reject-unterminated-body 1d84e3f31fee46a73a6c111e406ebb883e5645b2)
assert_pinned_blob(reject-ambiguous-mixed-direction 7e579225f25720da5255ecb47640831be6e3a1c7)
assert_pinned_blob(reject-reverse-mixed-unparenthesized 2727d012e5482c407c2e642b3612144e67fad767)
assert_pinned_blob(edge/two-argument-61 4089c524db1d076593994ad65acb5ca7f90eea32)
assert_pinned_blob(edge/preapplied-grouped-42 9a89ada18865fead0d92a7de75415957fbb5f67f)
assert_pinned_blob(edge/signed-i64-min bbc22347d7ccb0a5be1a7c2193f11c5f2f4805cc)
assert_pinned_blob(edge/checked-overflow 59bb890b54addc1659065ab55cd565771523bfce)
assert_pinned_blob(edge/reject-i64-positive-overflow 2e584ee01ee74a3a31e282cf0116957f9ff95bd1)
assert_pinned_blob(edge/reject-i64-negative-underflow 8b63b45e406db3e19aa793e0f7a627914623b9e0)
assert_pinned_blob(edge/reject-reserved-unsafe b159def3fa26ca6023395e1c546b95c1b929fd14)

set(guest_flags)
if(SANITIZERS)
  list(APPEND guest_flags -fsanitize=address,undefined -fno-omit-frame-pointer)
endif()

function(compile_and_execute name expected)
  set(source "${ROOT}/fixtures/functional-pipelines-v1/${name}.atto")
  set(generated "${OUT_DIR}/${name}.cpp")
  set(replay "${OUT_DIR}/${name}-replay.cpp")
  set(executable "${OUT_DIR}/${name}")
  # CTest reruns must remain clean even when an earlier run generated guests.
  file(REMOVE "${generated}" "${replay}" "${executable}")
  execute_process(COMMAND "${FORGE}" --check "${source}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "")
    message(FATAL_ERROR "${name}: admission rejected ${rc}: ${err}")
  endif()
  execute_process(COMMAND "${FORGE}" "${source}" -o "${generated}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "" OR NOT EXISTS "${generated}")
    message(FATAL_ERROR "${name}: code generation failed ${rc}: ${err}")
  endif()
  execute_process(COMMAND "${FORGE}" "${source}" -o "${replay}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${replay}")
    message(FATAL_ERROR "${name}: deterministic second compilation failed")
  endif()
  file(SHA256 "${generated}" first)
  file(SHA256 "${replay}" second)
  if(NOT "${first}" STREQUAL "${second}")
    message(FATAL_ERROR "${name}: emitted C++ is not deterministic")
  endif()
  execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror -pedantic
    ${guest_flags} "-I${ROOT}/include" "${generated}" -o "${executable}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "${name}: native build failed ${rc}: ${err}")
  endif()
  execute_process(COMMAND "${executable}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR
     NOT "${out}" STREQUAL "${expected}\n" OR NOT "${err}" STREQUAL "")
    message(FATAL_ERROR "${name}: native guest mismatch exit=${rc}, stdout=[${out}], stderr=[${err}]")
  endif()
  message(STATUS "ATTO_FORGE_FUNCTIONAL_GUEST_EXECUTED ${name}=${expected} sha256=${first}")
endfunction()

compile_and_execute(block-body 83)
compile_and_execute(inline-arrow-body 83)
compile_and_execute(reverse-associative 42)
compile_and_execute(mixed-parenthesized 42)

# Supplemental spec edge v1: real native execution.
function(compile_edge_guest name expected expected_status expected_error)
  set(source "${ROOT}/fixtures/functional-pipelines-v1/edge/${name}.atto")
  set(generated "${OUT_DIR}/edge-${name}.cpp")
  set(executable "${OUT_DIR}/edge-${name}")
  file(REMOVE "${generated}" "${executable}" "${generated}.part")
  execute_process(COMMAND "${FORGE}" --check "${source}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "")
    message(FATAL_ERROR "edge ${name}: accepted Atto program rejected: ${err}")
  endif()
  execute_process(COMMAND "${FORGE}" "${source}" -o "${generated}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${generated}" OR NOT "${err}" STREQUAL "")
    message(FATAL_ERROR "edge ${name}: missing compiled C++ output")
  endif()
  execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror -pedantic
    ${guest_flags} "-I${ROOT}/include" "${generated}" -o "${executable}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "edge ${name}: C++ native compilation failed: ${err}")
  endif()
  execute_process(COMMAND "${executable}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "${expected_status}" OR
     NOT "${out}" STREQUAL "${expected}" OR
     NOT "${err}" STREQUAL "${expected_error}")
    message(FATAL_ERROR "edge ${name}: native exit=${rc}, stdout=[${out}], stderr=[${err}]")
  endif()
  file(SHA256 "${generated}" digest)
  message(STATUS "ATTO_FORGE_EDGE_GUEST_EXECUTED ${name} sha256=${digest}")
endfunction()
compile_edge_guest(two-argument-61 "61\n" 0 "")
compile_edge_guest(preapplied-grouped-42 "42\n" 0 "")
compile_edge_guest(signed-i64-min "-9223372036854775808\n" 0 "")
compile_edge_guest(checked-overflow "" 70 "E_OVERFLOW\n")

# Invalid literal/authority cases must fail before guest emission.
foreach(row IN ITEMS
  "reject-i64-positive-overflow:E_LITERAL"
  "reject-i64-negative-underflow:E_LITERAL"
  "reject-reserved-unsafe:E_NAME")
  string(REPLACE ":" ";" parts "${row}")
  list(GET parts 0 name)
  list(GET parts 1 expected)
  set(source "${ROOT}/fixtures/functional-pipelines-v1/edge/${name}.atto")
  set(out_file "${OUT_DIR}/edge-${name}.cpp")
  file(REMOVE "${out_file}")
  execute_process(COMMAND "${FORGE}" --check "${source}"
    RESULT_VARIABLE check_rc OUTPUT_VARIABLE check_out ERROR_VARIABLE check_err)
  if(NOT "${check_rc}" STREQUAL "2" OR NOT "${check_out}" STREQUAL ""
     OR NOT "${check_err}" STREQUAL "${expected}\n")
    message(FATAL_ERROR "edge ${name}: invalid source accepted by --check")
  endif()
  execute_process(COMMAND "${FORGE}" "${source}" -o "${out_file}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${out_file}"
     OR NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "${expected}\n")
    message(FATAL_ERROR "edge ${name}: rejected source produced an artifact")
  endif()
endforeach()


function(reject_no_artifact name diagnostic)
  set(source "${ROOT}/fixtures/functional-pipelines-v1/${name}.atto")
  set(output "${OUT_DIR}/${name}.cpp")
  file(REMOVE "${output}")
  execute_process(COMMAND "${FORGE}" --check "${source}"
    RESULT_VARIABLE check_rc OUTPUT_VARIABLE check_out ERROR_VARIABLE check_err)
  string(FIND "${check_err}" "${diagnostic}" check_found)
  if(NOT "${check_rc}" STREQUAL "2" OR check_found EQUAL -1 OR NOT "${check_out}" STREQUAL "")
    message(FATAL_ERROR "${name}: invalid source accepted in check mode")
  endif()
  execute_process(COMMAND "${FORGE}" "${source}" -o "${output}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  string(FIND "${err}" "${diagnostic}" emit_found)
  if(NOT "${rc}" STREQUAL "2" OR emit_found EQUAL -1 OR
     NOT "${out}" STREQUAL "" OR EXISTS "${output}")
    message(FATAL_ERROR "${name}: rejection left an artifact, rc=${rc}")
  endif()
  message(STATUS "ATTO_FORGE_FUNCTIONAL_REJECT_NO_ARTIFACT ${name}")
endfunction()

reject_no_artifact(reject-return-type E_TYPE)
reject_no_artifact(reject-unterminated-body E_PARSE)
reject_no_artifact(reject-ambiguous-mixed-direction E_MIXED_PIPE)
reject_no_artifact(reject-reverse-mixed-unparenthesized E_MIXED_PIPE)

file(WRITE "${OUT_DIR}/negative-1.atto" "fnc main(): int { val a = b; val b = 42; return a; }\n")
file(WRITE "${OUT_DIR}/negative-2.atto" "fnc main(): int { val a = 1; val a = 2; return a; }\n")
file(WRITE "${OUT_DIR}/negative-3.atto" "fnc double(int x): int -> x * 2; fnc main(): int -> 20 |> double(21);\n")
file(WRITE "${OUT_DIR}/negative-4.atto" "fnc main(): int -> 21 <| 42;\n")
file(WRITE "${OUT_DIR}/negative-5.atto" "fnc main(): int -> 20 |> missing;\n")
file(WRITE "${OUT_DIR}/negative-6.atto" "fnc main(): int -> 1 + true;\n")
file(WRITE "${OUT_DIR}/negative-7.atto" "fnc main(): int -> 9223372036854775808;\n")
file(WRITE "${OUT_DIR}/negative-8.atto" "fnc main(): int -> 1 / 0;\n")
file(WRITE "${OUT_DIR}/negative-9.atto" "fnc double(int x): int -> x*2; fnc main(): int -> double <| 1 |> double;\n")
file(WRITE "${OUT_DIR}/negative-10.atto" "fnc main(): int -> main();\n")

foreach(idx RANGE 1 10)
  set(source "${OUT_DIR}/negative-${idx}.atto")
  set(output "${OUT_DIR}/negative-${idx}.cpp")
  file(REMOVE "${output}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${output}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${output}" OR
     NOT "${out}" STREQUAL "" OR "${err}" STREQUAL "")
    message(FATAL_ERROR "extra_negative ${idx}: unexpected acceptance/artifact")
  endif()
endforeach()

# '/' on two integers gives a double, so no quotient may be emitted for it.
# This emitter has no whole-number division and refuses it by name.
foreach(case "85 / 2|E_INT_DIVISION" "1 / 0|E_INT_DIVISION"
             "Integer.div_trunc(85, 2)|E_INT_DIV_TRUNC_UNSUPPORTED")
  string(REPLACE "|" ";" case "${case}")
  list(GET case 0 expr)
  list(GET case 1 expected)
  set(source "${OUT_DIR}/int-division.atto")
  set(output "${OUT_DIR}/int-division.cpp")
  file(WRITE "${source}" "pub fnc main(): int { return ${expr}; }\n")
  file(REMOVE "${output}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${output}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  string(FIND "${err}" "${expected}:" found)
  if(NOT "${rc}" STREQUAL "2" OR found EQUAL -1 OR EXISTS "${output}" OR NOT "${out}" STREQUAL "")
    message(FATAL_ERROR "integer division ${expr}: rc=${rc}; diagnostic=[${err}]")
  endif()
endforeach()

# The signed 64-bit minimum requires special parsing and C++ emission;
# its positive magnitude must remain a rejected literal.
set(boundary_source "${OUT_DIR}/i64-min.atto")
set(boundary_cpp "${OUT_DIR}/i64-min.cpp")
set(boundary_bin "${OUT_DIR}/i64-min")
file(WRITE "${boundary_source}" "pub fnc main(): int -> -9223372036854775808;\n")
file(REMOVE "${boundary_cpp}" "${boundary_bin}")
execute_process(COMMAND "${FORGE}" "${boundary_source}" -o "${boundary_cpp}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${boundary_cpp}" OR
   NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "")
  message(FATAL_ERROR "signed i64 minimum rejected before native compilation: ${err}")
endif()
execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror -pedantic
  ${guest_flags} "-I${ROOT}/include" "${boundary_cpp}" -o "${boundary_bin}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0")
  message(FATAL_ERROR "signed i64 minimum produced invalid generated C++: ${err}")
endif()
execute_process(COMMAND "${boundary_bin}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0" OR
   NOT "${out}" STREQUAL "-9223372036854775808\n" OR
   NOT "${err}" STREQUAL "")
  message(FATAL_ERROR "signed i64 minimum native guest mismatch ${rc}: ${out} ${err}")
endif()

# Checked arithmetic overflow is a runtime rejection, not wraparound.
set(overflow_source "${OUT_DIR}/i64-overflow.atto")
set(overflow_cpp "${OUT_DIR}/i64-overflow.cpp")
set(overflow_bin "${OUT_DIR}/i64-overflow")
file(WRITE "${overflow_source}" "pub fnc main(): int -> 9223372036854775807 + 1;\n")
file(REMOVE "${overflow_cpp}" "${overflow_bin}")
execute_process(COMMAND "${FORGE}" "${overflow_source}" -o "${overflow_cpp}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${overflow_cpp}")
  message(FATAL_ERROR "overflow guest source should compile, but must trap when run")
endif()
execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror -pedantic
  ${guest_flags} "-I${ROOT}/include" "${overflow_cpp}" -o "${overflow_bin}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0")
  message(FATAL_ERROR "overflow guest source failed native build: ${err}")
endif()
execute_process(COMMAND "${overflow_bin}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "70" OR
   NOT "${out}" STREQUAL "" OR
   NOT "${err}" STREQUAL "E_OVERFLOW\n")
  message(FATAL_ERROR "overflow guest must reject with error 70, got ${rc}: ${out} ${err}")
endif()

file(WRITE "${OUT_DIR}/negative-11.atto"
  "pub fnc main(): int -> -9223372036854775809;\n")
set(rejected "${OUT_DIR}/negative-11.cpp")
file(REMOVE "${rejected}")
execute_process(COMMAND "${FORGE}" "${OUT_DIR}/negative-11.atto" -o "${rejected}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "2" OR EXISTS "${rejected}" OR
   NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "E_LITERAL\n")
  message(FATAL_ERROR "out-of-range signed i64 negative must fail with no artifact")
endif()

# Reserved authority/effect names cannot be compiled as ordinary scalar
# functions or lexical locals; this is a gate, not an actor implementation.
file(WRITE "${OUT_DIR}/negative-12.atto"
  "fnc unsafe(int x): int -> x; pub fnc main(): int -> unsafe(42);\n")
file(WRITE "${OUT_DIR}/negative-13.atto"
  "fnc await(int x): int -> x; pub fnc main(): int -> await(42);\n")
file(WRITE "${OUT_DIR}/negative-14.atto"
  "fnc pipe(int x): int -> x; pub fnc main(): int -> pipe(42);\n")
foreach(idx RANGE 12 14)
  set(output "${OUT_DIR}/negative-${idx}.cpp")
  file(REMOVE "${output}")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/negative-${idx}.atto"
    -o "${output}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${output}" OR
     NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "E_NAME\n")
    message(FATAL_ERROR "reserved authority name escaped the scalar compiler")
  endif()
endforeach()

# Filename-only output must be accepted in a real current working
# directory and remain no-clobber on its second invocation.
set(relative_cpp "${OUT_DIR}/relative-guest.cpp")
set(relative_bin "${OUT_DIR}/relative-guest")
file(REMOVE "${relative_cpp}" "${relative_bin}" "${relative_cpp}.part")
execute_process(COMMAND "${FORGE}" "${ROOT}/fixtures/functional-pipelines-v1/block-body.atto"
  -o "relative-guest.cpp"
  WORKING_DIRECTORY "${OUT_DIR}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${relative_cpp}" OR
   NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "")
  message(FATAL_ERROR "filename-only -o path rejected by the Forge compiler")
endif()
file(SHA256 "${relative_cpp}" relative_sha)
execute_process(COMMAND "${FORGE}" "${ROOT}/fixtures/functional-pipelines-v1/block-body.atto"
  -o "relative-guest.cpp"
  WORKING_DIRECTORY "${OUT_DIR}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(SHA256 "${relative_cpp}" observed_sha)
if(NOT "${rc}" STREQUAL "2" OR NOT "${relative_sha}" STREQUAL "${observed_sha}")
  message(FATAL_ERROR "relative-path no-overwrite compiler gate failed")
endif()
execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror -pedantic
  ${guest_flags} "-I${ROOT}/include" "${relative_cpp}" -o "${relative_bin}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0")
  message(FATAL_ERROR "relative-path native guest failed to compile: ${err}")
endif()
execute_process(COMMAND "${relative_bin}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "83\n" OR NOT "${err}" STREQUAL "")
  message(FATAL_ERROR "relative-path native guest result mismatch")
endif()

# Stale output must not be replaced, including output and temp symlinks.
set(safe_source "${ROOT}/fixtures/functional-pipelines-v1/block-body.atto")
set(guard "${OUT_DIR}/guarded.cpp")
set(guard_temp "${guard}.part")
set(protected "${OUT_DIR}/protected.txt")
file(WRITE "${protected}" "do not replace")
file(WRITE "${guard}" "preexisting output")
execute_process(COMMAND "${FORGE}" "${safe_source}" -o "${guard}"
  RESULT_VARIABLE rc)
file(READ "${guard}" kept)
if(NOT "${rc}" STREQUAL "2" OR NOT "${kept}" STREQUAL "preexisting output")
  message(FATAL_ERROR "Forge pipeline publisher overwrote a preexisting output")
endif()
file(REMOVE "${guard}")
file(CREATE_LINK "${protected}" "${guard}" SYMBOLIC RESULT link_result)
if(NOT "${link_result}" STREQUAL "0")
  message(FATAL_ERROR "cannot establish symlink output regression")
endif()
execute_process(COMMAND "${FORGE}" "${safe_source}" -o "${guard}"
  RESULT_VARIABLE rc)
file(READ "${protected}" kept)
if(NOT "${rc}" STREQUAL "2" OR NOT "${kept}" STREQUAL "do not replace")
  message(FATAL_ERROR "Forge pipeline publisher followed output symlink")
endif()
file(REMOVE "${guard}")
file(CREATE_LINK "${protected}" "${guard_temp}" SYMBOLIC RESULT link_result)
if(NOT "${link_result}" STREQUAL "0")
  message(FATAL_ERROR "cannot establish symlink temporary regression")
endif()
execute_process(COMMAND "${FORGE}" "${safe_source}" -o "${guard}"
  RESULT_VARIABLE rc)
file(READ "${protected}" kept)
if(NOT "${rc}" STREQUAL "2" OR NOT "${kept}" STREQUAL "do not replace"
   OR EXISTS "${guard}")
  message(FATAL_ERROR "Forge pipeline publisher followed temporary symlink")
endif()
file(REMOVE "${guard_temp}")
# A preexisting ordinary .part file must be neither truncated nor removed.
file(WRITE "${guard_temp}" "do not truncate")
execute_process(COMMAND "${FORGE}" "${safe_source}" -o "${guard}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(READ "${guard_temp}" kept)
if(NOT "${rc}" STREQUAL "2" OR NOT "${kept}" STREQUAL "do not truncate"
   OR EXISTS "${guard}")
  message(FATAL_ERROR "Forge functional writer truncated a competing regular .part file")
endif()
file(REMOVE "${guard_temp}")

# Private file mode is required for emitted code while still in a potentially
# multi-tenant build workspace. Linux runner's stat format is deterministic.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  execute_process(COMMAND stat -c "%a" "${relative_cpp}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE mode OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT "${rc}" STREQUAL "0" OR NOT "${mode}" STREQUAL "600")
    message(FATAL_ERROR "generated native source must be mode 0600 (saw ${mode})")
  endif()
endif()

# Source-level authority words must never be treated as scalar
# callables or names, regardless of whether they appear at declaration,
# parameter, or local-binding positions.
foreach(keyword IN ITEMS sync task yield)
  foreach(location IN ITEMS function parameter local)
    if(location STREQUAL "function")
      set(source "fnc ${keyword}(int x): int -> x; pub fnc main(): int -> 42 |> ${keyword};")
    elseif(location STREQUAL "parameter")
      set(source "fnc f(int ${keyword}): int -> 42; pub fnc main(): int -> f(1);")
    else()
      set(source "pub fnc main(): int { val ${keyword} = 42; return ${keyword}; }")
    endif()
    set(input "${OUT_DIR}/reserved-${keyword}-${location}.atto")
    set(generated "${OUT_DIR}/reserved-${keyword}-${location}.cpp")
    file(WRITE "${input}" "${source}\n")
    file(REMOVE "${generated}")
    execute_process(COMMAND "${FORGE}" "${input}" -o "${generated}"
      RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
    if(NOT "${rc}" STREQUAL "2" OR EXISTS "${generated}" OR
       NOT "${stdout}" STREQUAL "" OR NOT "${stderr}" STREQUAL "E_NAME\n")
      message(FATAL_ERROR "reserved ${keyword}/${location} admitted or emitted guest")
    endif()
  endforeach()
endforeach()

# Real concurrency/native race test of the actual Forge CLI, only on Linux
# where linkat(AT_EMPTY_PATH) publishes its O_TMPFILE inode without names.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  execute_process(
    COMMAND bash "${ROOT}/tests/functional_publication_race.sh"
      "${FORGE}"
      "${ROOT}/fixtures/functional-pipelines-v1/block-body.atto"
      "${OUT_DIR}" "${CXX}" "${ROOT}/include" ${guest_flags}
    RESULT_VARIABLE publication_rc
    OUTPUT_VARIABLE publication_out
    ERROR_VARIABLE publication_err)
  if(NOT "${publication_rc}" STREQUAL "0" OR
     NOT "${publication_out}" MATCHES "ATTO_FORGE_LINUX_FD_PUBLICATION_PASS")
    message(FATAL_ERROR
      "Forge Linux fd-anchored publisher gate failed: exit=${publication_rc}
stdout=${publication_out}
stderr=${publication_err}")
  endif()
  message(STATUS "${publication_out}")
endif()

message(STATUS "ATTO_FORGE_FUNCTIONAL_GUEST_MATRIX=7 native_guests_including_min_overflow_and_relative_path 27 negative_no_artifacts")

# Explicit host grant for the unchanged comparator guest. The effectful
# profile separates guest stdout and bounded process exit status.
assert_pinned_blob(comparator-function-pipeline a29743b5ca5c415fd5896186cdeb88e2eb406dcf)
set(source "${ROOT}/fixtures/functional-pipelines-v1/comparator-function-pipeline.atto")
set(generated "${OUT_DIR}/comparator.cpp")
set(native "${OUT_DIR}/comparator")
file(REMOVE "${generated}" "${native}")
execute_process(COMMAND "${FORGE}" "${source}" -o "${generated}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "2" OR NOT "${err}" STREQUAL "E_PERMISSION\n" OR EXISTS "${generated}")
  message(FATAL_ERROR "comparator default authority must reject: ${rc} ${err}")
endif()
execute_process(COMMAND "${FORGE}" --allow-stdio --check "${source}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0" OR NOT "${out}${err}" STREQUAL "")
  message(FATAL_ERROR "comparator granted check failed: ${rc} ${err}")
endif()
execute_process(COMMAND "${FORGE}" --allow-stdio "${source}" -o "${generated}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${generated}" OR NOT "${out}${err}" STREQUAL "")
  message(FATAL_ERROR "comparator codegen failed: ${rc} ${err}")
endif()
execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror -pedantic
  ${guest_flags} "-I${ROOT}/include" "${generated}" -o "${native}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0")
  message(FATAL_ERROR "comparator native build failed: ${err}")
endif()
execute_process(COMMAND "${native}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "121" OR NOT "${out}" STREQUAL "121\n" OR NOT "${err}" STREQUAL "")
  message(FATAL_ERROR "comparator oracle mismatch: ${rc} [${out}] [${err}]")
endif()
message(STATUS "ATTO_FORGE_COMPARATOR_PIPELINE_NATIVE_PASS")
function(reject_stdout name content expected)
  set(src "${OUT_DIR}/stdout-${name}.atto")
  set(dst "${OUT_DIR}/stdout-${name}.cpp")
  file(WRITE "${src}" "${content}")
  file(REMOVE "${dst}")
  execute_process(COMMAND "${FORGE}" --allow-stdio "${src}" -o "${dst}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "2" OR NOT "${err}" STREQUAL "${expected}\n" OR EXISTS "${dst}")
    message(FATAL_ERROR "stdout negative ${name}: ${rc} ${err}")
  endif()
endfunction()
reject_stdout(member "pub fnc main(): int { stdio.read(42); return 42; }" E_STDIO)
reject_stdout(bool "pub fnc main(): int { stdio.println(true); return 42; }" E_TYPE)
reject_stdout(symbol "pub fnc main(): int { stdio.println(missing); return 42; }" E_SYMBOL)
reject_stdout(helper "fnc f(): int { stdio.println(1); return 1; } pub fnc main(): int { return f(); }" E_PERMISSION)
reject_stdout(effect-call "fnc f(): int { return main(); } pub fnc main(): int { stdio.println(1); return 1; }" E_EFFECT_CALL)


# Immediate tuple pipeline stages: annotation must not alter scalar IR or
# argument ordering. The guest source is compiled by the actual Forge CLI
# and the C++ compiler, not substituted with a host-side oracle.
foreach(input IN ITEMS 4 2)
  if(input EQUAL 4)
    set(expected 42)
  else()
    set(expected 22)
  endif()
  unset(baseline_hash)
  foreach(style IN ITEMS inferred colon fat grouped_colon grouped_fat postfix prefix_angle prefix_bullet)
    set(suffix "")
    set(prefix "")
    if(style STREQUAL "prefix_angle")
      set(clause "")
      set(prefix "<int> ")
    elseif(style STREQUAL "prefix_bullet")
      set(clause "")
      set(prefix "int • ")
    elseif(style STREQUAL "inferred")
      set(clause "")
    elseif(style STREQUAL "colon")
      set(clause ": int")
    elseif(style STREQUAL "fat")
      set(clause "=> int")
    elseif(style STREQUAL "grouped_colon")
      set(clause "(: int)")
    elseif(style STREQUAL "grouped_fat")
      set(clause "(=> int)")
    else()
      set(clause "")
      set(suffix " as <int>")
    endif()
    set(stem "${OUT_DIR}/tuple-result-${input}-${style}")
    file(WRITE "${stem}.atto" "pub fnc main(): int { return (${input}, 2) |> ${prefix}|(a, b)| ${clause} -> a * 10 + b${suffix}; }\n")
    file(REMOVE "${stem}.cpp" "${stem}-0" "${stem}-2")
    execute_process(COMMAND "${FORGE}" "${stem}.atto" -o "${stem}.cpp"
      TIMEOUT 15 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${stem}.cpp" OR NOT "${out}${err}" STREQUAL "")
      message(FATAL_ERROR "tuple result ${style}: codegen failed: ${rc} ${err}")
    endif()
    file(SHA256 "${stem}.cpp" digest)
    if(style STREQUAL "inferred")
      set(baseline_hash "${digest}")
    elseif(NOT "${digest}" STREQUAL "${baseline_hash}")
      message(FATAL_ERROR "tuple result ${style}: generated source differs from inference")
    endif()
    foreach(opt IN ITEMS 0 2)
      execute_process(COMMAND "${CXX}" -std=c++20 "-O${opt}" -Wall -Wextra -Werror -pedantic
        ${guest_flags} "-I${ROOT}/include" "${stem}.cpp" -o "${stem}-${opt}"
        TIMEOUT 60 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
      if(NOT "${rc}" STREQUAL "0")
        message(FATAL_ERROR "tuple result ${style}: native build failed: ${err}")
      endif()
      execute_process(COMMAND "${stem}-${opt}" TIMEOUT 10
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
      if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "${expected}\n" OR NOT "${err}" STREQUAL "")
        message(FATAL_ERROR "tuple result ${style}: native output mismatch: ${rc} ${out} ${err}")
      endif()
    endforeach()
  endforeach()
endforeach()

function(reject_tuple_result name expression diagnostic)
  set(stem "${OUT_DIR}/tuple-result-reject-${name}")
  file(WRITE "${stem}.atto" "pub fnc main(): int { return ${expression}; }\n")
  file(REMOVE "${stem}.cpp")
  execute_process(COMMAND "${FORGE}" "${stem}.atto" -o "${stem}.cpp"
    TIMEOUT 15 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${stem}.cpp" OR
     NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "${diagnostic}\n")
    message(FATAL_ERROR "tuple result ${name}: rejection mismatch: ${rc} ${err}")
  endif()
endfunction()
reject_tuple_result(type "(4, 2) |> |(a, b)| (: bool) -> a" E_TYPE)
reject_tuple_result(body "(4, 2) |> |(a, b)| (=> int) -> true" E_TYPE)
reject_tuple_result(unclosed "(4, 2) |> |(a, b)| (: int -> a" E_PARSE)
reject_tuple_result(duplicate "(4, 2) |> |(a, b)| (: int) => int -> a" E_PARSE)
reject_tuple_result(split_fat "(4, 2) |> |(a, b)| (= > int) -> a" E_PARSE)
reject_tuple_result(arity "(4, 2) |> |(a, b, c)| (: int) -> a" E_ARITY)
reject_tuple_result(unknown "(4, 2) |> |(a, b)| (: int) -> missing" E_SYMBOL)
reject_tuple_result(postfix_type "(4, 2) |> |(a, b)| -> a as <bool>" E_TYPE)
reject_tuple_result(postfix_duplicate "(4, 2) |> |(a, b)| (: int) -> a as <int>" E_PARSE)
reject_tuple_result(postfix_twice "(4, 2) |> |(a, b)| -> a as <int> as <int>" E_PARSE)
reject_tuple_result(postfix_nested "(4, 2) |> |(a, b)| -> (a as <int>)" E_PARSE)
reject_tuple_result(postfix_unclosed "(4, 2) |> |(a, b)| -> a as <int" E_PARSE)
reject_tuple_result(prefix_type "(4, 2) |> <bool> |(a,b)| -> a" E_TYPE)
reject_tuple_result(prefix_bullet_type "(4, 2) |> bool • |(a,b)| -> a" E_TYPE)
reject_tuple_result(prefix_double "(4, 2) |> <int> |(a,b)| : int -> a" E_PARSE)
reject_tuple_result(prefix_postfix "(4, 2) |> int • |(a,b)| -> a as <int>" E_PARSE)
message(STATUS "ATTO_FORGE_TUPLE_RESULT_NATIVE_MATRIX=32 guest_runs 16 negative_no_artifacts")

# Closed scalar const lambda calls: both source spellings must emit the
# same checked native source, with argument evaluation once in source order.
function(closed_guest name body expected)
  set(stem "${OUT_DIR}/closed-prefix-${name}")
  file(WRITE "${stem}.atto" "pub fnc main(): int { ${body} }\n")
  file(REMOVE "${stem}.cpp" "${stem}-0" "${stem}-2")
  execute_process(COMMAND "${FORGE}" "${stem}.atto" -o "${stem}.cpp"
    TIMEOUT 15 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${stem}.cpp" OR NOT "${out}${err}" STREQUAL "")
    message(FATAL_ERROR "closed prefix ${name}: codegen failed: ${rc} ${err}")
  endif()
  file(SHA256 "${stem}.cpp" digest)
  set("closed_hash_${name}" "${digest}" PARENT_SCOPE)
  foreach(opt IN ITEMS 0 2)
    execute_process(COMMAND "${CXX}" -std=c++20 "-O${opt}" -Wall -Wextra -Werror -pedantic
      ${guest_flags} "-I${ROOT}/include" "${stem}.cpp" -o "${stem}-${opt}"
      TIMEOUT 60 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0")
      message(FATAL_ERROR "closed prefix ${name}: build failed: ${err}")
    endif()
    execute_process(COMMAND "${stem}-${opt}" TIMEOUT 10
      RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "${expected}\n" OR NOT "${err}" STREQUAL "")
      message(FATAL_ERROR "closed prefix ${name}: output mismatch: ${rc} ${out} ${err}")
    endif()
  endforeach()
endfunction()
closed_guest(angle "const f = <int> |int x| -> x * 2; return f(21);" 42)
closed_guest(bullet "const f = int • |int x| -> x * 2; return f(21);" 42)
closed_guest(repeat "const f = <int> |x: int| -> x * 2; return f(10) + f(11);" 42)
closed_guest(block "const f = int • |int x| -> { return x * 2; }; return f(9);" 18)
closed_guest(nullary_angle "const f = <int> || -> 31; return f();" 31)
closed_guest(nullary_bullet "const f = int • || -> 31; return f();" 31)
closed_guest(mixed "const f = <int> |int x,y: int| -> x-y; return f(3*7,1+3);" 17)
if(NOT closed_hash_angle STREQUAL closed_hash_bullet OR NOT closed_hash_nullary_angle STREQUAL closed_hash_nullary_bullet)
  message(FATAL_ERROR "closed prefix spellings generated different native source")
endif()
function(reject_closed name body diagnostic)
  set(stem "${OUT_DIR}/closed-prefix-reject-${name}")
  file(WRITE "${stem}.atto" "pub fnc main(): int { ${body} }\n")
  file(REMOVE "${stem}.cpp")
  execute_process(COMMAND "${FORGE}" "${stem}.atto" -o "${stem}.cpp"
    TIMEOUT 15 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${stem}.cpp" OR NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "${diagnostic}\n")
    message(FATAL_ERROR "closed prefix ${name}: rejection mismatch: ${rc} ${err}")
  endif()
endfunction()
reject_closed(type "const f = <bool> |int x| -> x; return f(42);" E_TYPE)
reject_closed(body "const f = int • |int x| -> true; return f(42);" E_TYPE)
reject_closed(capture "val a = 1; const f = <int> |int x| -> x+a; return f(41);" E_SYMBOL)
reject_closed(duplicate "const f = int • |int x| : int -> x; return f(42);" E_PARSE)
reject_closed(arity "const f = <int> |int x| -> x; return f();" E_ARITY)
reject_closed(escape "const f = int • |int x| -> x; return f;" E_UNSUPPORTED)
reject_closed(fallthrough "const f = <int> || -> {}; return f();" E_PARSE)
reject_closed(duplicate_param "const f = <int> |int x,int x| -> x; return f(1,2);" E_DUP_PARAM)
reject_closed(no_pipe "const f = int • (int x) -> x; return f(42);" E_PARSE)
reject_closed(postfix "const f = <int> |int x| -> x as <int>; return f(42);" E_PARSE)
message(STATUS "ATTO_FORGE_CLOSED_PREFIX_NATIVE_MATRIX=14 guest_runs 10 negative_no_artifacts")

# Accepted unused bindings, helpers, and discarded tuple values must produce
# warning-clean native C++ without removing eager checked evaluation.
function(check_discarded_stage name program expected_rc expected_out expected_err)
  set(stem "${OUT_DIR}/discarded-stage-${name}")
  file(WRITE "${stem}.atto" "${program}\n")
  file(REMOVE "${stem}.cpp" "${stem}-0" "${stem}-2")
  execute_process(COMMAND "${FORGE}" "${stem}.atto" -o "${stem}.cpp"
    TIMEOUT 15 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${stem}.cpp" OR NOT "${out}${err}" STREQUAL "")
    message(FATAL_ERROR "discarded stage ${name}: codegen failed: ${rc} ${err}")
  endif()
  foreach(opt IN ITEMS 0 2)
    execute_process(COMMAND "${CXX}" -std=c++20 "-O${opt}" -Wall -Wextra -Werror -pedantic
      ${guest_flags} "-I${ROOT}/include" "${stem}.cpp" -o "${stem}-${opt}"
      TIMEOUT 60 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0")
      message(FATAL_ERROR "discarded stage ${name}: strict native build failed: ${err}")
    endif()
    execute_process(COMMAND "${stem}-${opt}" TIMEOUT 10
      RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "${expected_rc}" OR NOT "${out}" STREQUAL "${expected_out}" OR NOT "${err}" STREQUAL "${expected_err}")
      message(FATAL_ERROR "discarded stage ${name}: native outcome mismatch: ${rc} [${out}] [${err}]")
    endif()
  endforeach()
endfunction()
check_discarded_stage(unused "fnc dead(int ignored): int -> 1; fnc keep(int a, int ignored): int -> a; pub fnc main(): int { val unused = 5; return (40, 1 + 2) |> |(a, _)| -> keep(a, 9); }" 0 "40\n" "")
check_discarded_stage(call "fnc add(int a, int b): int -> a + b; pub fnc main(): int -> (42, add(1, 2)) |> |(a, _)| -> a;" 0 "42\n" "")
check_discarded_stage(tuple_overflow "pub fnc main(): int -> (42, 9223372036854775807 + 1) |> |(a, _)| -> a;" 70 "" "E_OVERFLOW\n")
check_discarded_stage(local_overflow "pub fnc main(): int { val unused = 9223372036854775807 + 1; return 42; }" 70 "" "E_OVERFLOW\n")
check_discarded_stage(intermediate_positive "pub fnc main(): int -> (922337203685477581, -3) |> |(a, b)| -> a * 10 + b;" 70 "" "E_OVERFLOW\n")
check_discarded_stage(intermediate_negative "pub fnc main(): int -> (-922337203685477581, 2) |> |(a, b)| -> a * 10 + b;" 70 "" "E_OVERFLOW\n")
message(STATUS "ATTO_FORGE_DISCARDED_STAGE_NATIVE_MATRIX=12 guest_runs")


# Dynamic input regression for emitted helpers (not a guest argument ABI).
# Independent oracle: unsigned sign-bit addition and repeated addition for x*10.
set(d "${OUT_DIR}/dynamic-stage")
file(MAKE_DIRECTORY "${d}")
file(WRITE "${d}/stage.atto" [=[fnc stage(int a, int b): int -> (a, b) |> |(x, y)| -> x * 10 + y;
fnc multiply(int a): int -> a * 10;
pub fnc main(): int -> stage(4, 2);
]=])
file(REMOVE "${d}/guest.cpp")
execute_process(COMMAND "${FORGE}" "${d}/stage.atto" -o "${d}/guest.cpp"
  TIMEOUT 15 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${d}/guest.cpp" OR NOT "${out}${err}" STREQUAL "")
  message(FATAL_ERROR "dynamic stage codegen failed: ${rc} ${err}")
endif()
file(WRITE "${d}/wrapper.cpp" [=[
#define main atto_generated_entry
#include "guest.cpp"
#undef main
#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <limits>
using I = std::int64_t;
using U = std::uint64_t;
constexpr U sign = U{1} << 63;
constexpr I lo = std::numeric_limits<I>::min(), hi = std::numeric_limits<I>::max();
std::optional<I> oracle_add(I a, I b) {
  const U x = std::bit_cast<U>(a), y = std::bit_cast<U>(b), z = x + y;
  if (((x ^ z) & (y ^ z) & sign) != 0) return std::nullopt;
  return std::bit_cast<I>(z);
}
std::optional<I> oracle_mul(I a) {
  std::optional<I> p = I{0};
  for (int i = 0; i < 10 && p; ++i) p = oracle_add(*p, a);
  return p;
}
int main() {
  U seed;
  if (!(std::cin >> seed) || seed == 0) return 2;
  std::size_t count = 0, values = 0, mul_fail = 0, add_fail = 0;
  auto check = [&](I a, I b) {
    const auto product = oracle_mul(a);
    const auto expected = product ? oracle_add(*product, b) : std::nullopt;
    if (f_multiply(a) != product || f_stage(a,b) != expected) {
      std::cerr << "dynamic mismatch: " << a << ' ' << b << '\n';
      return false;
    }
    ++count;
    if (!product) ++mul_fail;
    else if (!expected) ++add_fail;
    else ++values;
    return true;
  };
  constexpr std::array<I,24> edges{lo,lo+1,lo+2,lo+9,lo/10-1,lo/10,lo/10+1,
    -11,-10,-2,-1,0,1,2,9,10,11,hi/10-1,hi/10,hi/10+1,hi-9,hi-2,hi-1,hi};
  for (I a : edges) for (I b : edges) if (!check(a,b)) return 1;
  for (I a=-16; a<=16; ++a) for (I b=-16; b<=16; ++b) if (!check(a,b)) return 1;
  auto next = [&]() {
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    return std::bit_cast<I>(seed);
  };
  for (int i=0; i<4096; ++i) {
    const I a=next(), b=next(), c=next()/10;
    if (!check(a,b) || !check(c,b)) return 1;
    const I p = *oracle_mul(c);
    const I t = p>=0 ? hi-p : lo-p;
    if (!check(c,t) || !check(c,t+(p>=0 ? -1 : 1))) return 1;
    if (!check(c,p==0 ? t : t+(p>=0 ? 1 : -1))) return 1;
  }
  if (!check(hi/10+1,-3) || !check(lo/10-1,2)) return 1;
  if (count != 22147 || !values || !mul_fail || !add_fail) return 3;
  std::cout << "ATTO_FORGE_DYNAMIC_STAGE_PASS " << count << ' ' << values << ' '
            << mul_fail << ' ' << add_fail << '\n';
}
]=])
foreach(opt IN ITEMS 0 2)
  file(REMOVE "${d}/native-${opt}")
  execute_process(COMMAND "${CXX}" -std=c++20 "-O${opt}" -Wall -Wextra -Werror -pedantic
    ${guest_flags} "-I${ROOT}/include" "${d}/wrapper.cpp" -o "${d}/native-${opt}"
    TIMEOUT 60 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "dynamic stage build failed: ${rc} ${err}")
  endif()
  # Fixed seed/category receipts independently derived with unbounded integers.
  foreach(row IN ITEMS
      "42864:12862 3939 5346"
      "1:12891 3919 5337"
      "18446744073709551615:12935 3900 5312"
      "123456789:12900 3956 5291")
    string(REPLACE ":" ";" fields "${row}")
    list(GET fields 0 seed)
    list(GET fields 1 counts)
    file(WRITE "${d}/seed.txt" "${seed}\n")
    execute_process(COMMAND "${d}/native-${opt}" INPUT_FILE "${d}/seed.txt"
      TIMEOUT 15 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0" OR NOT "${err}" STREQUAL "" OR
       NOT "${out}" STREQUAL "ATTO_FORGE_DYNAMIC_STAGE_PASS 22147 ${counts}\n")
      message(FATAL_ERROR "dynamic stage seed ${seed}: outcome mismatch: ${rc} [${out}] [${err}]")
    endif()
    message(STATUS "seed=${seed}: ${out}")
  endforeach()
  foreach(seed IN ITEMS 0 invalid)
    file(WRITE "${d}/seed.txt" "${seed}\n")
    execute_process(COMMAND "${d}/native-${opt}" INPUT_FILE "${d}/seed.txt"
      TIMEOUT 15 RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "2" OR NOT "${out}${err}" STREQUAL "")
      message(FATAL_ERROR "dynamic stage invalid seed ${seed}: expected quiet exit 2")
    endif()
  endforeach()
endforeach()

# Additional closed-call controls: nested calls, lexical scope, unused
# parameters and eager checked evaluation in ignored arguments.
closed_guest(nested "const f = <int> |int x| -> x + 1; return f(f(40));" 42)
closed_guest(scope "val x = 40; const f = <int> |int x| -> x+1; return f(x)+1;" 42)
closed_guest(unused_param "const f = <int> |int x, int y| -> x; return f(42, 1+2);" 42)
check_discarded_stage(closed_argument_overflow "pub fnc main(): int { const f = <int> |int x,int y| -> x; return f(42,9223372036854775807+1); }" 70 "" "E_OVERFLOW\n")
check_discarded_stage(closed_body_overflow "pub fnc main(): int { const f = int • |int x| -> x*10-3; return f(922337203685477581); }" 70 "" "E_OVERFLOW\n")
check_discarded_stage(prefix_tuple_overflow "pub fnc main(): int { return (42,9223372036854775807+1) |> <int> |(x,_)| -> x; }" 70 "" "E_OVERFLOW\n")
reject_tuple_result(prefix_arity "(4, 2) |> <int> |(a,b,c)| -> a" E_ARITY)
reject_closed(duplicate_local "val f = 1; const f = <int> || -> 42; return f();" E_DUP_LOCAL)
reject_closed(pipeline_scope "const f = <int> |int x| -> x; return 42 |> f;" E_UNSUPPORTED)
reject_closed(call_limit "const f = <int> || -> 1; return f()+f()+f()+f()+f()+f()+f()+f()+f()+f()+f()+f()+f()+f()+f()+f()+f();" E_LIMIT)
message(STATUS "ATTO_FORGE_CLOSED_PREFIX_ADDITIONAL_MATRIX=12 guest_runs 4 negative_no_artifacts")
