# Executed restricted .atto -> native C++ -> binary guest verification.
if(NOT DEFINED ROOT OR NOT DEFINED FORGE OR NOT DEFINED CXX OR NOT DEFINED OUT_DIR)
  message(FATAL_ERROR "missing scalar guest integration variables")
endif()
set(guest_flags)
if(SANITIZERS)
  list(APPEND guest_flags -fsanitize=address,undefined -fno-omit-frame-pointer)
endif()
file(MAKE_DIRECTORY "${OUT_DIR}")
function(verify_guest fixture want_rc want_out want_err)
  set(source "${ROOT}/fixtures/scalar-v1/${fixture}.atto")
  set(cpp "${OUT_DIR}/${fixture}.cpp")
  set(binary "${OUT_DIR}/${fixture}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "${fixture}: frontend failed: ${rc}: ${err}")
  endif()
  execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror
    ${guest_flags} "-I${ROOT}/include" "${cpp}" ${ARGN} -o "${binary}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "${fixture}: generated C++ build failed: ${err}")
  endif()
  execute_process(COMMAND "${binary}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "${want_rc}" OR
     NOT "${out}" STREQUAL "${want_out}" OR
     NOT "${err}" STREQUAL "${want_err}")
    message(FATAL_ERROR "${fixture}: compiled guest returned ${rc}, stdout=[${out}], stderr=[${err}]")
  endif()
endfunction()
verify_guest(int32-alias "0" "42\n" "")
verify_guest(arithmetic "0" "34\n" "")
verify_guest(angle-return "0" "42\n" "")
verify_guest(pair-stored-short "0" "42\n" "")
verify_guest(pair-stored-expanded "0" "42\n" "")
verify_guest(pair-stored-factory "0" "42\n" "")
verify_guest(pair-stored-quoted "0" "42\n" "")
verify_guest(pair-stored-different "0" "42\n" "")
verify_guest(pair-stored-mixed "0" "42\n" "")
# Actual guest, not just parser acceptance: Greek case, Han and supplementary scalar names.
verify_guest(unicode_identifiers "0" "42\n" "")

# Ordinary scalar value copies: execute the real generated native guests.
# Keep the source value live after rebinding and preserve lexical slot updates.
set(arrow_cases
  "let int b=21|let int a<-b|return a+b"
  "let int a=0|let int b=21|set a<-b|return a+b"
  "let int a<-42|return a"
  "let int a=0|set a<-42|return a"
  "let int a<-21+21|return a"
  "let x=43|val int y=1|set x<-x^^y|return x"
  "let a=0|let b=21|set a<-b|set b<-0|return a+21"
  "let int a=21|let int a<-a|return a+a")
set(arrow_id 0)
foreach(body IN LISTS arrow_cases)
  math(EXPR arrow_id "${arrow_id}+1")
  string(REPLACE "|" ";" body "${body}")
  set(source "${OUT_DIR}/arrow-${arrow_id}.atto")
  set(cpp "${OUT_DIR}/arrow-${arrow_id}.cpp")
  file(REMOVE "${cpp}")
  file(WRITE "${source}" "fnc main():int {${body};}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}"
    RESULT_VARIABLE rc ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${cpp}")
    message(FATAL_ERROR "arrow ${arrow_id}: compiler failed: ${rc}: ${err}")
  endif()
  foreach(opt O0 O2)
    set(binary "${OUT_DIR}/arrow-${arrow_id}-${opt}")
    file(REMOVE "${binary}")
    execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror "-${opt}"
      ${guest_flags} "-I${ROOT}/include" "${cpp}" -o "${binary}"
      RESULT_VARIABLE rc ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0")
      message(FATAL_ERROR "arrow ${arrow_id} ${opt}: C++ failed: ${err}")
    endif()
    execute_process(COMMAND "${binary}" RESULT_VARIABLE rc OUTPUT_VARIABLE out
      ERROR_VARIABLE err TIMEOUT 10)
    if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "42\n" OR NOT "${err}" STREQUAL "")
      message(FATAL_ERROR "arrow ${arrow_id} ${opt}: wrong guest result ${rc} [${out}] [${err}]")
    endif()
  endforeach()
endforeach()
# Denials must not leave a newly emitted C++ artifact.
set(arrow_bad_cases
  "const int a<-42|return a"
  "let int a=0|set! a<-42|return a"
  "let int a=42|set a<-a|return a"
  "let int a=0|set a=42|return a"
  "let int a=0|a=42|return a"
  "let int a=0|a<-42|return a"
  "let int a< -42|return a"
  "let int a=0|set missing<-42|return a")
foreach(body IN LISTS arrow_bad_cases)
  math(EXPR arrow_id "${arrow_id}+1")
  string(REPLACE "|" ";" body "${body}")
  set(source "${OUT_DIR}/arrow-bad-${arrow_id}.atto")
  set(cpp "${OUT_DIR}/arrow-bad-${arrow_id}.cpp")
  file(REMOVE "${cpp}")
  file(WRITE "${source}" "fnc main():int {${body};}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}" RESULT_VARIABLE rc)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${cpp}")
    message(FATAL_ERROR "arrow denial ${arrow_id}: unexpected status/artifact ${rc}")
  endif()
endforeach()
message(STATUS "FORGE_ARROW_NATIVE_GUEST_PASS positive=16 negative=8")

# Contextual Product local slice: execute the real compiler and generated
# native binary at both O0 and O2. No separate reference evaluator.
set(product_cases
  "const t=()|return 42"
  "const Tuple t=()|const Record r=()|const Record s={}|return 42"
  "const Tuple t=(42)|return t[0]"
  "const Tuple t=(42,)|return t[0]"
  "const x=(42)|return x"
  "const t=(40,2)|return t[0]+t[1]"
  "const t=()|const Record r=()|const Record s={}|const Tuple a=(20)|const b=(20,2)|return a[0]+b[0]+b[1]"
  "const t=(/* empty */)|return 42"
  "const a=40|const b=2|const r={:a,:b}|return r.a+r.b"
  "const int a=40|const int b=2|const r=(:,a,b)|return r.a+r.b"
  "const a=42|const r=(:a)|return r.a"
  "const a=42|const r=.{:a}|return r.a"
  "const a=42|const r={x:a}|return r.x"
  "const a=42|const Record r={:a}|return r.a"
  "const r={:}|return 42"
  "const Record r={:}|return 42"
  "const a=40|const b=2|const r={:,a,b}|return r.a+r.b"
  "const a=40|const b=2|const r={:,:a,:b}|return r.a+r.b"
  "const a=40|const b=2|const r={:,a,:b}|return r.a+r.b"
  "const a=40|const r={:,a,b:2}|return r.a+r.b"
  "const a=-7|const r={:,a}|return r.a+49"
  "const r=(:)|const s=.{}|return 42")
set(product_id 0)
foreach(body IN LISTS product_cases)
  math(EXPR product_id "${product_id}+1")
  string(REPLACE "|" ";" body "${body}")
  set(source "${OUT_DIR}/product-${product_id}.atto")
  set(cpp "${OUT_DIR}/product-${product_id}.cpp")
  file(WRITE "${source}" "fnc main():int {${body};}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}" RESULT_VARIABLE rc ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "product ${product_id}: frontend failed: ${err}")
  endif()
  foreach(opt O0 O2)
    set(binary "${OUT_DIR}/product-${product_id}-${opt}")
    execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror "-${opt}"
      ${guest_flags} "-I${ROOT}/include" "${cpp}" -o "${binary}"
      RESULT_VARIABLE rc ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0")
      message(FATAL_ERROR "product ${product_id} ${opt}: C++ failed: ${err}")
    endif()
    execute_process(COMMAND "${binary}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "42\n" OR NOT "${err}" STREQUAL "")
      message(FATAL_ERROR "product ${product_id} ${opt}: wrong guest result ${rc} [${out}] [${err}]")
    endif()
  endforeach()
endforeach()
# Use fresh paths: a rejection cannot leave a newly emitted executable input.
set(product_bad_cases
  "const t=()|return t[0]"
  "const Record r=()|return r[0]"
  "const x=(42)|return x[0]"
  "const Tuple t=(42)|return t"
  "const t=()|const Record t=()|return 0"
  "const t=()|const Record r=t|return 0"
  "const r={:,}|return 0"
  "const r={:,42}|return 0"
  "const r={:,missing}|return 0"
  "const a=42|const r={:,a,:a}|return 0"
  "const a=42|const b=1|const r={:a,b}|return 0"
  "const a=42|const r=.{:,a}|return 0"
  "const Tuple t={:}|return 0"
  "const r={:,x=>42}|return 0"
  "const r=(:,missing)|return 0"
  "const a=42|const r={:a,a:1}|return 0"
  "const a=42|const r={x: :a}|return 0"
  "const r=(:,)|return 0"
  "const r=. {}|return 0"
  "const r=.{x:=42}|return 0"
  "const a=42|const r=(:,a)|return r"
  "val a=42|const r={:a}|return r.a")
foreach(body IN LISTS product_bad_cases)
  math(EXPR product_id "${product_id}+1")
  string(REPLACE "|" ";" body "${body}")
  set(source "${OUT_DIR}/product-bad-${product_id}.atto")
  set(cpp "${OUT_DIR}/product-bad-${product_id}.cpp")
  file(REMOVE "${cpp}")
  file(WRITE "${source}" "fnc main():int {${body};}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}" RESULT_VARIABLE rc)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${cpp}")
    message(FATAL_ERROR "product negative ${product_id}: accepted or emitted an artifact")
  endif()
endforeach()

verify_guest(overflow "70" "" "E_OVERFLOW\n")
verify_guest(divzero "71" "" "E_DIVZERO\n")
verify_guest(minimum "0" "-9223372036854775808\n" "")

set(scope_host "${ROOT}/tests/scalar_telemetry_runtime.cpp")
unset(ENV{ATTO_TEST_SCOPE_COUNT})
verify_guest(scoped-return "0" "42\n" "" "${scope_host}")
set(ENV{ATTO_TEST_SCOPE_COUNT} 3)
verify_guest(scoped-return "0" "42\n" "" "${scope_host}")
set(ENV{ATTO_TEST_SCOPE_COUNT} 1)
verify_guest(scoped-overflow "70" "" "E_OVERFLOW\n" "${scope_host}")
unset(ENV{ATTO_TEST_SCOPE_COUNT})
# Observe completed inner and outer scope release before acquiring sibling
# spans; unlike teardown-only counts this rejects postponed destruction.
set(ENV{ATTO_TEST_SCOPE_COUNT} 4)
set(ENV{ATTO_TEST_BOUNDARY_ORDER} 1)
verify_guest(scoped-release-boundary "0" "42\n" "" "${scope_host}")
unset(ENV{ATTO_TEST_BOUNDARY_ORDER})
unset(ENV{ATTO_TEST_SCOPE_COUNT})

set(invalid "${OUT_DIR}/invalid.atto")
set(stale "${OUT_DIR}/invalid.cpp")
file(WRITE "${invalid}" "fnc main(): int {return os.read_env(\"HOME\");}")
file(WRITE "${stale}" "stale source")
execute_process(COMMAND "${FORGE}" "${invalid}" -o "${stale}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(READ "${stale}" after_invalid)
if(NOT "${rc}" STREQUAL "2" OR NOT "${after_invalid}" STREQUAL "stale source")
  message(FATAL_ERROR "invalid source deleted or changed existing output")
endif()
string(REPEAT "1" 17000 huge)
file(WRITE "${OUT_DIR}/huge.atto" "${huge}")
execute_process(COMMAND "${FORGE}" "${OUT_DIR}/huge.atto" -o "${stale}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(READ "${stale}" after_size_reject)
if(NOT "${rc}" STREQUAL "2" OR NOT "${after_size_reject}" STREQUAL "stale source")
  message(FATAL_ERROR "oversized source deleted or changed existing output")
endif()

# Guard output and temp-path direct symlink clobber.
set(protected_file "${OUT_DIR}/protected.txt")
file(WRITE "${protected_file}" "do not overwrite")
set(link_input "${OUT_DIR}/symlink-input.atto")
file(WRITE "${link_input}" "fnc main(): int {return 7;}")
set(link_output "${OUT_DIR}/symlink-output.cpp")
set(link_temp "${OUT_DIR}/symlink-output.cpp.part")
file(CREATE_LINK "${protected_file}" "${link_temp}" SYMBOLIC RESULT link_result)
if(NOT "${link_result}" STREQUAL "0")
  message(FATAL_ERROR "cannot establish temporary symlink regression")
endif()
execute_process(COMMAND "${FORGE}" "${link_input}" -o "${link_output}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(READ "${protected_file}" protected_bytes)
if(NOT "${rc}" STREQUAL "2" OR
   NOT "${protected_bytes}" STREQUAL "do not overwrite")
  message(FATAL_ERROR "temporary symlink redirected native source write")
endif()
file(REMOVE "${link_temp}")
file(CREATE_LINK "${OUT_DIR}/does-not-exist" "${link_output}"
  SYMBOLIC RESULT link_result)
if(NOT "${link_result}" STREQUAL "0")
  message(FATAL_ERROR "cannot establish dangling symlink regression")
endif()
execute_process(COMMAND "${FORGE}" "${link_input}" -o "${link_output}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "2" OR NOT IS_SYMLINK "${link_output}")
  message(FATAL_ERROR "dangling output symlink was not rejected")
endif()
file(REMOVE "${link_output}")
file(WRITE "${link_temp}" "do not overwrite")
execute_process(COMMAND "${FORGE}" "${link_input}" -o "${link_output}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
file(READ "${link_temp}" tmp_bytes)
if(NOT "${rc}" STREQUAL "2" OR NOT "${tmp_bytes}" STREQUAL "do not overwrite")
  message(FATAL_ERROR "pre-existing temporary file was overwritten")
endif()
file(REMOVE "${link_temp}")

verify_guest(bitwise "0" "15\n" "")
verify_guest(bitwise_precedence "0" "1\n" "")

verify_guest(shift_logical "0" "9223372036854775807\n" "")
verify_guest(shift_arithmetic "0" "-1\n" "")
verify_guest(shift_masked "0" "1\n" "")
verify_guest(shift_oversized_count "72" "" "E_SHIFT_DISTANCE\n")
verify_guest(shift_negative_count "72" "" "E_SHIFT_DISTANCE\n")

verify_guest(minimum_padded "0" "-9223372036854775808\n" "")

# Reject symlinked parent directories; the target must not receive generated code.
set(target_dir "${OUT_DIR}/parent-target")
set(alias_dir "${OUT_DIR}/alias-parent")
file(MAKE_DIRECTORY "${target_dir}")
file(CREATE_LINK "${target_dir}" "${alias_dir}" SYMBOLIC RESULT link_result)
if(NOT "${link_result}" STREQUAL "0")
  message(FATAL_ERROR "cannot create symlink-parent regression")
endif()
set(alias_output "${alias_dir}/redirected.cpp")
execute_process(COMMAND "${FORGE}" "${link_input}" -o "${alias_output}"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "2" OR EXISTS "${target_dir}/redirected.cpp")
  message(FATAL_ERROR "parent-symlink path admitted")
endif()
file(REMOVE "${alias_dir}")
execute_process(COMMAND "${FORGE}" "${link_input}" -o "${OUT_DIR}/missing-parent/file.cpp"
  RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
if(NOT "${rc}" STREQUAL "2")
  message(FATAL_ERROR "nonexistent output directory was not rejected")
endif()

verify_guest(comments "0" "14\n" "")

verify_guest(return_arrow "0" "42\n" "")
verify_guest(return_block_arrow "0" "42\n" "")
verify_guest(return_prefix "0" "42\n" "")
verify_guest(return_bare_prefix "0" "42\n" "")

verify_guest(depth_boundary "0" "42\n" "")
verify_guest(unary_depth_boundary "0" "42\n" "")

verify_guest(infer_colon "0" "42\n" "")
verify_guest(infer_arrow "0" "42\n" "")
verify_guest(infer_block "0" "42\n" "")
verify_guest(infer_prefix "0" "42\n" "")
verify_guest(infer_bare_prefix "0" "42\n" "")

# Symbolic checked casts are carrier identities in this signed-i64 frontend.
# Exercise native compiler output, not only AST acceptance.
function(verify_cast_expr name expr want_rc want_out want_err)
  set(source "${OUT_DIR}/cast-${name}.atto")
  set(cpp "${OUT_DIR}/cast-${name}.cpp")
  set(binary "${OUT_DIR}/cast-${name}")
  file(WRITE "${source}" "${quantity_declarations}\npub fnc main() -> int { return ${expr}; }\n")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "cast-${name}: compiler rejected: ${err}")
  endif()
  execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror
    ${guest_flags} "-I${ROOT}/include" "${cpp}" -o "${binary}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "cast-${name}: native build failed: ${err}")
  endif()
  execute_process(COMMAND "${binary}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 10)
  if(NOT "${rc}" STREQUAL "${want_rc}" OR NOT "${out}" STREQUAL "${want_out}" OR NOT "${err}" STREQUAL "${want_err}")
    message(FATAL_ERROR "cast-${name}: status=${rc} stdout=[${out}] stderr=[${err}]")
  endif()
  message(STATUS "CAST_NATIVE_PASS ${name}")
endfunction()
verify_cast_expr(prefix "<i64>(40+2)" 0 "42\n" "")
verify_cast_expr(postfix "(40+2)::<i64>" 0 "42\n" "")
verify_cast_expr(keyword "(40+2) as i64" 0 "42\n" "")
verify_cast_expr(chained "(21::<int>)::<i64> * 2" 0 "42\n" "")
verify_cast_expr(minimum "(-9223372036854775808)::<i64>" 0 "-9223372036854775808\n" "")
verify_cast_expr(overflow "<i64>(9223372036854775807+1)" 70 "" "E_OVERFLOW\n")
verify_cast_expr(divzero "(Integer.div_trunc(1,0))::<i64>" 71 "" "E_DIVZERO\n")
# `/` on two integers gives a double: refuse it, and leave no artifact.
foreach(expr IN ITEMS "85 / 2" "84 / 2" "1 / 0" "2 * (85 / 2)" "(85 / 2)::<i64>")
  file(WRITE "${OUT_DIR}/int-division.atto" "pub fnc main(): int { return ${expr}; }")
  file(REMOVE "${OUT_DIR}/int-division.cpp" "${OUT_DIR}/int-division.cpp.part")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/int-division.atto" -o "${OUT_DIR}/int-division.cpp"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "2" OR NOT "${out}" STREQUAL "" OR
     NOT "${err}" MATCHES "^E_INT_DIVISION byte=[0-9]+: .*Integer[.]div_trunc" OR
     EXISTS "${OUT_DIR}/int-division.cpp" OR EXISTS "${OUT_DIR}/int-division.cpp.part")
    message(FATAL_ERROR "integer division ${expr}: rc=${rc}; diagnostic=[${err}]")
  endif()
endforeach()
verify_cast_expr(div_trunc "Integer.div_trunc(85, 2)" 0 "42\n" "")
verify_cast_expr(div_trunc_negative "Integer.div_trunc(-85, 2)" 0 "-42\n" "")
verify_cast_expr(div_trunc_overflow "Integer.div_trunc(-9223372036854775808, -1)" 70 "" "E_OVERFLOW\n")
foreach(expr IN ITEMS "42::<bool>" "<bool>42" "42 as bool" "42::<i32>" "42.<Second>" "<Second>42" "42::<i64" "<i64 42" "42 : : <i64>")
  file(WRITE "${OUT_DIR}/cast-invalid.atto" "pub fnc main() -> int {return ${expr};}")
  file(WRITE "${OUT_DIR}/cast-invalid.cpp" "ATTO_EXISTING_OUTPUT_SENTINEL")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/cast-invalid.atto" -o "${OUT_DIR}/cast-invalid.cpp"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  file(READ "${OUT_DIR}/cast-invalid.cpp" retained)
  if(NOT "${rc}" STREQUAL "2" OR NOT "${retained}" STREQUAL "ATTO_EXISTING_OUTPUT_SENTINEL" OR EXISTS "${OUT_DIR}/cast-invalid.cpp.part")
    message(FATAL_ERROR "invalid cast failed retention/rejection: rc=${rc}; retained=[${retained}]; diagnostic=[${err}]")
  endif()
  file(REMOVE "${OUT_DIR}/cast-invalid-fresh.cpp" "${OUT_DIR}/cast-invalid-fresh.cpp.part")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/cast-invalid.atto" -o "${OUT_DIR}/cast-invalid-fresh.cpp"
    RESULT_VARIABLE fresh_rc OUTPUT_VARIABLE fresh_out ERROR_VARIABLE fresh_err TIMEOUT 15)
  if(NOT "${fresh_rc}" STREQUAL "2" OR EXISTS "${OUT_DIR}/cast-invalid-fresh.cpp" OR EXISTS "${OUT_DIR}/cast-invalid-fresh.cpp.part")
    message(FATAL_ERROR "invalid cast emitted artifact: rc=${fresh_rc}; diagnostic=[${fresh_err}]")
  endif()
  message(STATUS "CAST_NATIVE_REJECT ${expr}")
endforeach()

# Scale-one dimensional arithmetic must survive actual native emission.
set(quantity_declarations "define dimension Time; define dimension Length; define unit Second: Time; define unit Meter: Length; define unit Tick: Time = Second; define unit Millis: Time = Second / 1000; define unit Kilo: Time = 1000 * Second; define unit Round: Time = Millis * 1000;")
verify_cast_expr(unit-dot "84.<Second> / 2.<Second>" 0 "42\n" "")
verify_cast_expr(unit-convert-down "42000<Millis>.to_unit<Second>() / 1<Second>" 0 "42\n" "")
verify_cast_expr(unit-convert-up "42<Second>.to_unit<Millis>() / 1000<Millis>" 0 "42\n" "")
verify_cast_expr(unit-convert-kilo "42<Kilo>.to_unit<Second>() / 1000<Second>" 0 "42\n" "")
verify_cast_expr(unit-normalize "42<Round> / 1<Second>" 0 "42\n" "")
verify_cast_expr(unit-cross-cancel "(21<Millis>*2<Kilo>)/(1<Second>*1<Second>)" 0 "42\n" "")
verify_cast_expr(unit-convert-large "9223372036854775800<Millis>.to_unit<Millis>()/1<Millis>" 0 "9223372036854775800\n" "")
verify_cast_expr(unit-compact "84<Second> / 2<Second>" 0 "42\n" "")
verify_cast_expr(unit-alias "84<Second> / 2<Tick>" 0 "42\n" "")
verify_cast_expr(unit-keyword-precedence "((40+2) as Second) / 1<Second>" 0 "42\n" "")
verify_cast_expr(unit-keyword-low-precedence "(40+2 as Second) / 1<Second>" 0 "42\n" "")
verify_cast_expr(unit-legacy "84::<Second> / 2::<Second>" 0 "42\n" "")
verify_cast_expr(unit-keyword "(84 as Second) / (2 as Second)" 0 "42\n" "")
verify_cast_expr(unit-add "(40.<Meter> + 2.<Meter>) / 1.<Meter>" 0 "42\n" "")
verify_cast_expr(unit-sub "(44.<Meter> - 2.<Meter>) / 1.<Meter>" 0 "42\n" "")
verify_cast_expr(unit-product "(21.<Meter> * 2.<Second>) / (1.<Second> * 1.<Meter>)" 0 "42\n" "")
verify_cast_expr(unit-velocity "(84.<Meter> / 2.<Second>) * 1.<Second> / 1.<Meter>" 0 "42\n" "")
verify_cast_expr(unit-negation "-(-42.<Meter>) / 1.<Meter>" 0 "42\n" "")
verify_cast_expr(unit-cast "(42::<i64>).<Second> / 1.<Second>" 0 "42\n" "")
verify_cast_expr(unit-zero "1.<Second> / 0.<Second>" 71 "" "E_DIVZERO\n")
verify_cast_expr(unit-overflow "(9223372036854775807.<Second> + 1.<Second>) / 1.<Second>" 70 "" "E_OVERFLOW\n")
verify_cast_expr(unit-div-overflow "-9223372036854775808.<Second> / -1.<Second>" 70 "" "E_OVERFLOW\n")
foreach(expr IN ITEMS "1<Millis>.to_unit<Second>()/1<Second>" "9223372036854775807<Second>.to_unit<Millis>()/1<Millis>" "1<Second>.to_unit<Meter>()/1<Meter>" "(42<Second>).to_unit<Millis>()/1<Millis>" "1<Second>/1<Millis>" "(1<Second>/1<Millis>).<Second>/1<Second>" "(1<Second>+1<Millis>)/1<Second>" "84 <Second> / 2<Second>" "84/*split*/<Second> / 2<Second>" "1.<Meter> + 1.<Second>" "1.<Meter> - 1" "1.<Meter>" "1.<Time>" "1.<Missing>" "1.<Meter>.<Meter>" "1.<Meter>::<i64>" "<i64>(1.<Meter>)" "1.<Meter> as i64" "<Meter>1" "1.<int>" "1.<Meter> & 1" "~1.<Meter>" "1.<Meter> % 1.<Meter>" "1.<Meter> <<< 1" "1.<Meter> / 1.<Second>" "1.<Meter> * 1.<Meter>")
  file(WRITE "${OUT_DIR}/unit-invalid.atto" "${quantity_declarations}\npub fnc main() -> int {return ${expr};}")
  file(WRITE "${OUT_DIR}/unit-invalid.cpp" "ATTO_EXISTING_OUTPUT_SENTINEL")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/unit-invalid.atto" -o "${OUT_DIR}/unit-invalid.cpp"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  file(READ "${OUT_DIR}/unit-invalid.cpp" retained)
  if(NOT "${rc}" STREQUAL "2" OR NOT "${retained}" STREQUAL "ATTO_EXISTING_OUTPUT_SENTINEL" OR EXISTS "${OUT_DIR}/unit-invalid.cpp.part")
    message(FATAL_ERROR "invalid unit failed retention/rejection: rc=${rc}; retained=[${retained}]; diagnostic=[${err}]")
  endif()
  file(REMOVE "${OUT_DIR}/unit-invalid-fresh.cpp" "${OUT_DIR}/unit-invalid-fresh.cpp.part")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/unit-invalid.atto" -o "${OUT_DIR}/unit-invalid-fresh.cpp"
    RESULT_VARIABLE fresh_rc OUTPUT_VARIABLE fresh_out ERROR_VARIABLE fresh_err TIMEOUT 15)
  if(NOT "${fresh_rc}" STREQUAL "2" OR EXISTS "${OUT_DIR}/unit-invalid-fresh.cpp" OR EXISTS "${OUT_DIR}/unit-invalid-fresh.cpp.part")
    message(FATAL_ERROR "invalid unit emitted artifact: rc=${fresh_rc}; diagnostic=[${fresh_err}]")
  endif()
  message(STATUS "UNIT_NATIVE_REJECT ${expr}")
endforeach()
foreach(decl IN ITEMS "define dimension Time\; define unit Second: Time\; define unit Tick: Time\;" "define dimension Time\; define dimension Length\; define unit Meter: Length\; define unit Tick: Time = Meter\;" "define dimension Time\; define unit Tick: Time = Second\; define unit Second: Time\;" "define dimension Time\; define dimension Time\;" "define unit Second: Missing\;" "define dimension Time\; define unit Time: Time\;" "define dimension Time\; define unit Second: Time\; define unit Second: Time\;" "define dimension Time\; define unit Second: Time\; define unit Millis: Time = Second / 0\;" "define dimension Time\; define unit Second: Time\; define unit Bad: Time = Second * -1\;" "define dimension Time\; define unit Second: Time\; define unit Huge: Time = Second * 9223372036854775807\; define unit H2: Time = Huge * 9223372036854775807\; define unit H3: Time = H2 * 9223372036854775807\; define unit H4: Time = H3 * 9223372036854775807\; define unit TooBig: Time = H4 * 9223372036854775807\;")
  string(REPLACE "\\;" ";" decl "${decl}")
  file(WRITE "${OUT_DIR}/unit-decl-invalid.atto" "${decl}\npub fnc main() -> int {return 42;}")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/unit-decl-invalid.atto" -o "${OUT_DIR}/unit-decl-invalid.cpp"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${OUT_DIR}/unit-decl-invalid.cpp")
    message(FATAL_ERROR "invalid unit declaration accepted: ${decl}")
  endif()
endforeach()

# Checked interval refinement source-to-native execution, not just host evaluation.
string(APPEND quantity_declarations " type Positive = int where self > 0 and units in Second; type Bounded = int where self >= 1 and self <= 42; type Signed = int where self >= -9223372036854775808 and self <= 9223372036854775807;")
verify_cast_expr(refine-prefix "<Positive>(42<Second>)/1<Second>" 0 "42\n" "")
verify_cast_expr(refine-postfix "(42<Second>)::<Positive>/1<Second>" 0 "42\n" "")
verify_cast_expr(refine-as "((40<Second>+2<Second>) as Positive)/1<Second>" 0 "42\n" "")
verify_cast_expr(refine-prefix-fail "<Positive>(0<Second>)/1<Second>" 73 "" "E_REFINEMENT_VIOLATION\n")
verify_cast_expr(refine-postfix-fail "(-1<Second>)::<Positive>/1<Second>" 73 "" "E_REFINEMENT_VIOLATION\n")
verify_cast_expr(refine-as-fail "(0<Second> as Positive)/1<Second>" 73 "" "E_REFINEMENT_VIOLATION\n")
verify_cast_expr(refine-bounded "<Bounded>(40+2)" 0 "42\n" "")
verify_cast_expr(refine-lower "1::<Bounded>" 0 "1\n" "")
verify_cast_expr(refine-upper-fail "43 as Bounded" 73 "" "E_REFINEMENT_VIOLATION\n")
verify_cast_expr(refine-lower-fail "0::<Bounded>" 73 "" "E_REFINEMENT_VIOLATION\n")
verify_cast_expr(refine-min "<Signed>(-9223372036854775808)" 0 "-9223372036854775808\n" "")
verify_cast_expr(refine-overflow "<Bounded>(9223372036854775807+1)" 70 "" "E_OVERFLOW\n")
verify_cast_expr(refine-divzero "<Bounded>(1<Second>/0<Second>)" 71 "" "E_DIVZERO\n")
verify_cast_expr(refine-nested "<Bounded>(<Bounded>43)" 73 "" "E_REFINEMENT_VIOLATION\n")
verify_cast_expr(refine-converted "42000<Millis>.to_unit<Second>()::<Positive>/1<Second>" 0 "42\n" "")
foreach(expr IN ITEMS "<Positive>42" "42<Millis>::<Positive>" "42<Meter> as Positive" "42.<Positive>" "42<Positive>" "<Bounded>(42<Second>)" "<Unknown>42" "(42<Second>)::<Positive>" "42::<Positive>.to_unit<Second>()")
  file(WRITE "${OUT_DIR}/refine-invalid.atto" "${quantity_declarations}\npub fnc main() -> int {return ${expr};}")
  file(WRITE "${OUT_DIR}/refine-invalid.cpp" "ATTO_EXISTING_OUTPUT_SENTINEL")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/refine-invalid.atto" -o "${OUT_DIR}/refine-invalid.cpp" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  file(READ "${OUT_DIR}/refine-invalid.cpp" retained)
  if(NOT "${rc}" STREQUAL "2" OR NOT "${retained}" STREQUAL "ATTO_EXISTING_OUTPUT_SENTINEL" OR EXISTS "${OUT_DIR}/refine-invalid.cpp.part")
    message(FATAL_ERROR "invalid refine failed retention/rejection: rc=${rc}; retained=[${retained}]; diagnostic=[${err}]")
  endif()
  file(REMOVE "${OUT_DIR}/refine-invalid-fresh.cpp" "${OUT_DIR}/refine-invalid-fresh.cpp.part")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/refine-invalid.atto" -o "${OUT_DIR}/refine-invalid-fresh.cpp"
    RESULT_VARIABLE fresh_rc OUTPUT_VARIABLE fresh_out ERROR_VARIABLE fresh_err TIMEOUT 15)
  if(NOT "${fresh_rc}" STREQUAL "2" OR EXISTS "${OUT_DIR}/refine-invalid-fresh.cpp" OR EXISTS "${OUT_DIR}/refine-invalid-fresh.cpp.part")
    message(FATAL_ERROR "invalid refine emitted artifact: rc=${fresh_rc}; diagnostic=[${fresh_err}]")
  endif()
endforeach()
foreach(decl IN ITEMS "type Bad = int where self > 9223372036854775807" "type Bad = int where self < -9223372036854775808" "type Bad = int where self >= 3 and self <= 2" "type Bad = int where self > 0 and units in Missing" "type Bad = i32 where self > 2147483647" "type Bad = int32 where self > 2147483647" "type Bad = int where self > 0 or self < -1" "type Positive = int where self > 1" "type Bad = int where self > = 0" "type Bad = int where self > 0 units in Second")
  file(WRITE "${OUT_DIR}/refine-decl-invalid.atto" "${quantity_declarations}\n${decl}; pub fnc main() -> int {return 42;}")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/refine-decl-invalid.atto" -o "${OUT_DIR}/refine-decl-invalid.cpp" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${OUT_DIR}/refine-decl-invalid.cpp")
    message(FATAL_ERROR "invalid refinement declaration accepted: ${decl}")
  endif()
endforeach()

# Immutable typed bindings, unused initializer ordering and independent read metadata.
function(verify_binding id body status stdout stderr)
  file(WRITE "${OUT_DIR}/binding-${id}.atto" "${quantity_declarations}\npub fnc main() -> int {${body}}")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/binding-${id}.atto" -o "${OUT_DIR}/binding-${id}.cpp" RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "binding compile failed ${id}: ${err}")
  endif()
  execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror ${guest_flags} "-I${ROOT}/include" "${OUT_DIR}/binding-${id}.cpp" -o "${OUT_DIR}/binding-${id}" RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 30)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "binding link failed ${id}: ${err}")
  endif()
  execute_process(COMMAND "${OUT_DIR}/binding-${id}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "${status}" OR NOT "${out}" STREQUAL "${stdout}" OR NOT "${err}" STREQUAL "${stderr}")
    message(FATAL_ERROR "binding outcome ${id}: ${rc} ${out} ${err}")
  endif()
  message(STATUS "BINDING_NATIVE_PASS ${id}")
endfunction()
verify_binding(inferred "val a = 42<Second>; return a/1<Second>;" 0 "42\n" "")
verify_binding(prefix "val Positive a = 42<Second>; return a/1<Second>;" 0 "42\n" "")
verify_binding(colon "val a: Positive = 42<Second>; return a/1<Second>;" 0 "42\n" "")
verify_binding(convert "val a = 42000<Millis>.to_unit<Second>(); val Positive b=a; return b/1<Second>;" 0 "42\n" "")
verify_binding(reuse "val a=21<Second>; return (a+a)/1<Second>;" 0 "42\n" "")
verify_binding(proof "val Bounded a=40+2; return a;" 0 "42\n" "")
verify_binding(unused-refine "val a=43::<Bounded>; return 42;" 73 "" "E_REFINEMENT_VIOLATION\n")
verify_binding(unused-div "val unused=1<Second>/0<Second>; return 42;" 71 "" "E_DIVZERO\n")
verify_binding(first-refine "val first=43::<Bounded>; val second=9223372036854775807+1; return 42;" 73 "" "E_REFINEMENT_VIOLATION\n")
verify_binding(first-overflow "val first=9223372036854775807+1; val second=43::<Bounded>; return 42;" 70 "" "E_OVERFLOW\n")
verify_binding(read-metadata "val a=42; val b=a.<Second>; return b/1<Second>+a-a;" 0 "42\n" "")
verify_binding(cast-proof "val a=1::<Bounded>; val Bounded b=a; return b+41;" 0 "42\n" "")
foreach(body IN ITEMS "val a=42<Second>\; return a\;" "val a=42<Second>\; val int b=a\; return b\;" "val Positive a=0<Second>\; return 42\;" "val Positive a=42<Millis>\; return 42\;" "val Bounded a=43\; return a\;" "val a=b\; val b=42\; return a\;" "val a=a\; return a\;" "val a=1\; val a=42\; return a\;" "val a=42\; a=0\; return a\;" "val a=42\; return a.<Second>\;" "val self=42\; return self\;" "val Second=42\; return Second\;" "val a=42<Second>\; return a.to_unit<Millis>()/1<Millis>\;")
  string(REPLACE "\\;" ";" body "${body}")
  file(WRITE "${OUT_DIR}/binding-invalid.atto" "${quantity_declarations}\npub fnc main() -> int {${body}}")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/binding-invalid.atto" -o "${OUT_DIR}/binding-invalid.cpp" RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${OUT_DIR}/binding-invalid.cpp")
    message(FATAL_ERROR "invalid binding accepted ${body}")
  endif()
endforeach()

# Preserve the parent branch's signed-minimum and zero-ratio regressions.
verify_cast_expr(unit-convert-min "-9223372036854775808<Second>.to_unit<Second>()/1<Second>" 0 "-9223372036854775808\n" "")
verify_cast_expr(unit-convert-min-down "-9223372036854775808<Millis>.to_unit<Millis>()/1<Millis>" 0 "-9223372036854775808\n" "")
set(saved_quantity_declarations "${quantity_declarations}")
set(quantity_declarations "define dimension Time; define unit Second: Time; define unit Big: Time = Second * 9223372036854775807; define unit Small: Time = Second / 9223372036854775807;")
verify_cast_expr(unit-zero-wide-ratio "42+0<Big>.to_unit<Small>()/1<Small>" 0 "42\n" "")
set(quantity_declarations "${saved_quantity_declarations}")

# Full statement bodies: evaluate initializers exactly once before the return.
function(verify_local_body name body want_rc want_out want_err)
  set(source "${OUT_DIR}/local-${name}.atto")
  set(cpp "${OUT_DIR}/local-${name}.cpp")
  set(binary "${OUT_DIR}/local-${name}")
  file(WRITE "${source}" "${quantity_declarations}\npub fnc main() -> int { ${body} }\n")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "local-${name}: compile rejected: ${err}")
  endif()
  execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror ${guest_flags} "-I${ROOT}/include" "${cpp}" -o "${binary}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 30)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "local-${name}: native build failed: ${err}")
  endif()
  execute_process(COMMAND "${binary}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 10)
  if(NOT "${rc}" STREQUAL "${want_rc}" OR NOT "${out}" STREQUAL "${want_out}" OR NOT "${err}" STREQUAL "${want_err}")
    message(FATAL_ERROR "local-${name}: rc=${rc}, stdout=${out}, stderr=${err}")
  endif()
  message(STATUS "LOCAL_NATIVE_PASS ${name}")
endfunction()
verify_local_body(velocity "val distance=84.<Meter>; val duration=2.<Second>; val speed=distance/duration; return speed*duration/2.<Meter>;" 0 "42\n" "")
verify_local_body(repeated "val distance=21.<Meter>; return (distance+distance)/1.<Meter>;" 0 "42\n" "")
verify_local_body(copy-attachment "val x=42; val distance=x.<Meter>; return distance/1.<Meter>+x-42;" 0 "42\n" "")
verify_local_body(unused "val unused=10.<Meter>; return 42;" 0 "42\n" "")
verify_local_body(unused-trap "val unused=1.<Second>/0.<Second>; return 42;" 71 "" "E_DIVZERO\n")
verify_local_body(order "val first=Integer.div_trunc(1,0); val second=9223372036854775807+1; return 42;" 71 "" "E_DIVZERO\n")
verify_local_body(order-reversed "val first=9223372036854775807+1; val second=Integer.div_trunc(1,0); return 42;" 70 "" "E_OVERFLOW\n")
foreach(body IN ITEMS "val using=1\; return using\;" "val dimension=1\; return dimension\;" "val unit=1\; return unit\;" "val Upper=42\; return Upper\;" "val distance=42.<Meter>\; return distance\;" "val x=1\; val x=2\; return x\;" "val x=y\; val y=42\; return x\;" "val x=x\; return x\;" "val x=1.<Meter>\; return x.<Meter>\;" "val x=1\; x=42\; return x\;")
  string(REPLACE "\\;" ";" body "${body}")
  file(WRITE "${OUT_DIR}/local-invalid.atto" "${quantity_declarations}\npub fnc main() -> int { ${body} }")
  file(WRITE "${OUT_DIR}/local-invalid.cpp" "ATTO_EXISTING_OUTPUT_SENTINEL")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/local-invalid.atto" -o "${OUT_DIR}/local-invalid.cpp"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  file(READ "${OUT_DIR}/local-invalid.cpp" retained)
  if(NOT "${rc}" STREQUAL "2" OR NOT "${retained}" STREQUAL "ATTO_EXISTING_OUTPUT_SENTINEL" OR EXISTS "${OUT_DIR}/local-invalid.cpp.part")
    message(FATAL_ERROR "invalid local failed retention/rejection: rc=${rc}; retained=[${retained}]; diagnostic=[${err}]")
  endif()
  file(REMOVE "${OUT_DIR}/local-invalid-fresh.cpp" "${OUT_DIR}/local-invalid-fresh.cpp.part")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/local-invalid.atto" -o "${OUT_DIR}/local-invalid-fresh.cpp"
    RESULT_VARIABLE fresh_rc OUTPUT_VARIABLE fresh_out ERROR_VARIABLE fresh_err TIMEOUT 15)
  if(NOT "${fresh_rc}" STREQUAL "2" OR EXISTS "${OUT_DIR}/local-invalid-fresh.cpp" OR EXISTS "${OUT_DIR}/local-invalid-fresh.cpp.part")
    message(FATAL_ERROR "invalid local emitted artifact: rc=${fresh_rc}; diagnostic=[${fresh_err}]")
  endif()
  message(STATUS "LOCAL_NATIVE_REJECT ${body}")
endforeach()


verify_cast_expr(unit-grouped-exact "84_000<Millis>.to_unit<Second>()/2<Second>" 0 "42\n" "")
verify_cast_expr(unit-grouped-min "-9_223_372_036_854_775_808<Second>/1<Second>" 0 "-9223372036854775808\n" "")
foreach(expr IN ITEMS "1_500<Millis>.to_unit<Second>()/1<Second>" "42_<Second>/1<Second>" "4__2<Second>/1<Second>" "9_223_372_036_854_775_808<Second>/1<Second>")
  file(WRITE "${OUT_DIR}/grouped-invalid.atto" "${quantity_declarations}\npub fnc main() -> int {return ${expr};}")
  execute_process(COMMAND "${FORGE}" "${OUT_DIR}/grouped-invalid.atto" -o "${OUT_DIR}/grouped-invalid.cpp" RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${OUT_DIR}/grouped-invalid.cpp")
    message(FATAL_ERROR "invalid grouped integer accepted: ${expr}")
  endif()
  if(expr MATCHES "^1_500" AND NOT err MATCHES "E_UNIT_INEXACT")
    message(FATAL_ERROR "wrong inexact grouped conversion category: ${err}")
  endif()
endforeach()


# Real compiler -> native C++ -> executable, or no artifact on denial.
function(verify_pair_case label expr expected diagnostic)
  set(source "${OUT_DIR}/pair-${label}.atto")
  set(cpp "${OUT_DIR}/pair-${label}.cpp")
  set(binary "${OUT_DIR}/pair-${label}")
  file(REMOVE "${cpp}" "${cpp}.part" "${binary}")
  file(WRITE "${source}" "pub fnc main(): int { return ${expr}; }\n")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 15)
  if(NOT "${diagnostic}" STREQUAL "")
    if(NOT "${rc}" STREQUAL "2" OR EXISTS "${cpp}" OR EXISTS "${cpp}.part" OR NOT err MATCHES "${diagnostic}")
      message(FATAL_ERROR "Pair ${label}: expected denial ${diagnostic}, rc=${rc}, err=${err}")
    endif()
    return()
  endif()
  if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${cpp}")
    message(FATAL_ERROR "Pair ${label}: compile failed: ${err}")
  endif()
  execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror
    ${guest_flags} "-I${ROOT}/include" "${cpp}" -o "${binary}"
    RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 30)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "Pair ${label}: native build failed: ${err}")
  endif()
  execute_process(COMMAND "${binary}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 10)
  if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "${expected}\n" OR NOT "${err}" STREQUAL "")
    message(FATAL_ERROR "Pair ${label}: wrong native result: ${rc}, ${out}, ${err}")
  endif()
endfunction()
verify_pair_case(plain [=[Pair.of("count",42).second]=] 42 "")
verify_pair_case(canonical [=[Pair.of<int>("count",42).second]=] 42 "")
verify_pair_case(compatible [=[Pair.of<string,int>("count",42).second]=] 42 "")
verify_pair_case(grouped [=[(Pair.of("first-name",20).second+1)*2]=] 42 "")
verify_pair_case(empty_key [=[Pair.of("",42).second]=] 42 "")
verify_pair_case(integer_key [=[Pair.of(42,5).second]=] "" E_PAIR_KEY_TYPE)
verify_pair_case(bool_key [=[Pair.of(true,5).second]=] "" E_PAIR_KEY_TYPE)
verify_pair_case(generic_key [=[Pair.of<int,int>(42,5).second]=] "" E_PAIR_KEY_TYPE)
verify_pair_case(escape [=[Pair.of("a",42)]=] "" E_PAIR_ESCAPE_UNSUPPORTED)
verify_pair_case(first [=[Pair.of("a",42).first]=] "" E_PAIR_PROJECTION_UNSUPPORTED)
verify_pair_case(overflow [=[Pair.of("a",9223372036854775808).second]=] "" E_PARSE_RANGE)
verify_pair_case(arithmetic [=[Pair.of("a",1+2).second]=] 3 "")
verify_pair_case(grouped_second [=[Pair.of<int>("a",(10+11)*2).second]=] 42 "")
verify_pair_case(unknown [=[Pair.of("a",missing).second]=] "" E_UNBOUND_LOCAL)
verify_pair_case(bool_second [=[Pair.of("a",true).second]=] "" E_PARSE_SYNTAX)
verify_pair_case(nested_second [=[Pair.of("a",Pair.of("b",42).second).second]=] 42 "")

# Exercise a helper call and a local value using the same source compiler.
set(dynamic_pair_source "${OUT_DIR}/pair-dynamic-local.atto")
set(dynamic_pair_cpp "${OUT_DIR}/pair-dynamic-local.cpp")
set(dynamic_pair_binary "${OUT_DIR}/pair-dynamic-local")
file(REMOVE "${dynamic_pair_cpp}" "${dynamic_pair_cpp}.part" "${dynamic_pair_binary}")
file(WRITE "${dynamic_pair_source}" "${quantity_declarations}\nfnc twice(Bounded n): int { return n*2; }\npub fnc main(): int { val Bounded n = 21; return Pair.of<int>(\"key\",twice(n)).second; }\n")
execute_process(COMMAND "${FORGE}" "${dynamic_pair_source}" -o "${dynamic_pair_cpp}"
  RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 15)
if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${dynamic_pair_cpp}")
  message(FATAL_ERROR "dynamic Pair helper compile failed: ${err}")
endif()
execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror ${guest_flags}
  "-I${ROOT}/include" "${dynamic_pair_cpp}" -o "${dynamic_pair_binary}"
  RESULT_VARIABLE rc ERROR_VARIABLE err TIMEOUT 30)
if(NOT "${rc}" STREQUAL "0")
  message(FATAL_ERROR "dynamic Pair helper native build failed: ${err}")
endif()
execute_process(COMMAND "${dynamic_pair_binary}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 10)
if(NOT "${rc}" STREQUAL "0" OR NOT "${out}" STREQUAL "42\n" OR NOT "${err}" STREQUAL "")
  message(FATAL_ERROR "dynamic Pair helper native mismatch: ${rc}, ${out}, ${err}")
endif()

verify_local_body(pair-trap "return Pair.of<int>(\"key\",Integer.div_trunc(1,0)).second;" 71 "" "E_DIVZERO\n")

# Eager scalar Entry: both selected and discarded arithmetic reach native C++.
verify_pair_case(entry_value [=[Entry.of<int,int>(10+1,(10+11)*2).value]=] 42 "")
verify_pair_case(entry_key [=[Entry.of(40+2,3*5).key]=] 42 "")
verify_pair_case(entry_escape [=[Entry.of(1,2)]=] "" E_ENTRY_ESCAPE_UNSUPPORTED)
verify_pair_case(entry_member [=[Entry.of(1,2).second]=] "" E_ENTRY_PROJECTION_UNSUPPORTED)
verify_pair_case(entry_witness [=[Entry.of<string,int>(1,2).value]=] "" E_ENTRY_PROJECTION_UNSUPPORTED)
verify_pair_case(entry_unknown [=[Entry.of(42,missing).key]=] "" E_UNBOUND_LOCAL)
verify_local_body(entry-key-trap "return Entry.of(42,Integer.div_trunc(1,0)).key;" 71 "" "E_DIVZERO\n")
verify_local_body(entry-value-trap "return Entry.of(Integer.div_trunc(1,0),42).value;" 71 "" "E_DIVZERO\n")

# Entry projections must preserve eager left-to-right faults even when the
# other member is selected. Distinct diagnostics make reordering observable.
verify_local_body(entry-key-order "return Entry.of(Integer.div_trunc(1,0),9223372036854775807+1).key;" 71 "" "E_DIVZERO\n")
verify_local_body(entry-value-order "return Entry.of(Integer.div_trunc(1,0),9223372036854775807+1).value;" 71 "" "E_DIVZERO\n")
verify_local_body(entry-key-order-reversed "return Entry.of(9223372036854775807+1,Integer.div_trunc(1,0)).key;" 70 "" "E_OVERFLOW\n")
verify_local_body(entry-value-order-reversed "return Entry.of(9223372036854775807+1,Integer.div_trunc(1,0)).value;" 70 "" "E_OVERFLOW\n")
verify_pair_case(entry_nested [=[Entry.of(Entry.of(20,21).value,Entry.of(21,22).key).key+21]=] 42 "")
verify_local_body(entry-reused-binding "val x=21; return Entry.of(x,x+1).key+x;" 0 "42\n" "")

# Closed integer contextual specialization: actual checked native guests.
set(context_header "define class Scale as pub static fnc apply::(int factor, int offset)(int value) -> int { return factor * value + offset; } end fnc main() -> int {")
set(context_cases
  "0|42|return Scale::(5,7).apply(7)"
  "0|42|return Scale::(offset=7,factor=5).apply(7)"
  "0|42|const x=Scale::(offset=7,factor=5)|const y=x|return y.apply(7)"
  "0|42|const x=Scale::(2,3)|const y=Scale::(5,7)|return y.apply(7)"
  "70|E_OVERFLOW|const x=Scale::(9223372036854775807+1,3)|return Scale::(5,7).apply(7)"
  "70|E_OVERFLOW|return Scale::(offset=9223372036854775807+1,factor=Integer.div_trunc(1,0)).apply(7)"
  "71|E_DIVZERO|return Scale::(offset=Integer.div_trunc(1,0),factor=9223372036854775807+1).apply(7)"
  "70|E_OVERFLOW|return Scale::(offset=9223372036854775807+1,factor=5).apply(Integer.div_trunc(1,0))")
set(context_id 0)
foreach(item IN LISTS context_cases)
  math(EXPR context_id "${context_id}+1")
  string(REGEX MATCH "^([0-9]+)[|]([^|]+)[|](.*)$" matched "${item}")
  set(want_rc "${CMAKE_MATCH_1}")
  set(want_text "${CMAKE_MATCH_2}")
  string(REPLACE "|" ";" body "${CMAKE_MATCH_3}")
  set(source "${OUT_DIR}/context-${context_id}.atto")
  set(cpp "${OUT_DIR}/context-${context_id}.cpp")
  file(WRITE "${source}" "${context_header}${body};}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}" RESULT_VARIABLE rc ERROR_VARIABLE err)
  if(NOT "${rc}" STREQUAL "0")
    message(FATAL_ERROR "context ${context_id}: frontend failed: ${err}")
  endif()
  foreach(opt O0 O2)
    set(binary "${OUT_DIR}/context-${context_id}-${opt}")
    execute_process(COMMAND "${CXX}" -std=c++20 -Wall -Wextra -Werror "-${opt}"
      ${guest_flags} "-I${ROOT}/include" "${cpp}" -o "${binary}"
      RESULT_VARIABLE rc ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "0")
      message(FATAL_ERROR "context ${context_id} ${opt}: C++ failed: ${err}")
    endif()
    execute_process(COMMAND "${binary}" RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT "${rc}" STREQUAL "${want_rc}")
      message(FATAL_ERROR "context ${context_id}: wrong status ${rc} [${out}] [${err}]")
    endif()
    if(want_rc STREQUAL "0")
      if(NOT "${out}" STREQUAL "${want_text}\n" OR NOT "${err}" STREQUAL "")
        message(FATAL_ERROR "context ${context_id}: wrong guest output")
      endif()
    elseif(NOT "${out}" STREQUAL "" OR NOT "${err}" STREQUAL "${want_text}\n")
      message(FATAL_ERROR "context ${context_id}: wrong fault order or output publication")
    endif()
  endforeach()
endforeach()
set(context_bad
  "return Scale::(offset=7,offset=5).apply(7)"
  "return Scale::(offset=7,5).apply(7)"
  "return Scale::(5,true).apply(7)"
  "return Scale::(5,7).apply(true)"
  "const x=Scale::(5,7)|return x"
  "return Scale::(5,7).apply(7)|const x=Scale::(5,7)"
  "return 1+Scale::(5,7).apply(7)"
  "const x=Scale::(5,7)|const x=Scale::(6,0)|return x.apply(7)")
foreach(body IN LISTS context_bad)
  math(EXPR context_id "${context_id}+1")
  string(REPLACE "|" ";" body "${body}")
  set(source "${OUT_DIR}/context-bad-${context_id}.atto")
  set(cpp "${OUT_DIR}/context-bad-${context_id}.cpp")
  file(REMOVE "${cpp}")
  file(WRITE "${source}" "${context_header}${body};}")
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}" RESULT_VARIABLE rc)
  if(NOT "${rc}" STREQUAL "2" OR EXISTS "${cpp}")
    message(FATAL_ERROR "context negative ${context_id}: accepted or emitted artifact")
  endif()
endforeach()

# Spec #302 sequence and ordinary-call distinction; actual native guests.
verify_guest(seq_scalar "0" "42\n" "")
verify_guest(seq_divzero "71" "" "E_DIVZERO\n")
verify_guest(seq_overflow "70" "" "E_OVERFLOW\n")
verify_guest(seq_bare_scalar "0" "42\n" "")
verify_guest(seq_bare_divzero "71" "" "E_DIVZERO\n")
verify_guest(seq_bare_overflow "70" "" "E_OVERFLOW\n")
verify_guest(seq_ordinary_call "0" "42\n" "")
verify_guest(seq_binding "0" "42\n" "")

# Recovered #52 fixture intentions and explicit task-local set grammar (#307).
verify_guest(sync_inline_discard "0" "42\n" "")
verify_guest(sync_inline_nested "0" "42\n" "")
verify_guest(sync_inline_statement "0" "42\n" "")
verify_guest(sync_inline_trap "71" "" "E_DIVZERO\n")
verify_guest(sync_inline_set "0" "42\n" "")
verify_guest(sync_inline_overwritten_trap "70" "" "E_OVERFLOW\n")


# Shared static suspension effect safety slice. This restricted scalar
# frontend must not compile unmarked await as an integer identity.
# Marked positives remain a separate conformance obligation.
set(suspension_negative_sources
  "fnc main():int {return await 42@}"
  "fnc main():int {return 42 |> await@}"
  "fnc main():int {if false {return await 41@} return 42@}"
  "fnc main():int {return (await (40+2))@}")
set(suspension_id 0)
foreach(source_text IN LISTS suspension_negative_sources)
  math(EXPR suspension_id "${suspension_id}+1")
  string(REPLACE "@" ";" source_text "${source_text}")
  set(source "${OUT_DIR}/suspension-unmarked-${suspension_id}.atto")
  set(cpp "${OUT_DIR}/suspension-unmarked-${suspension_id}.cpp")
  file(REMOVE "${cpp}" "${cpp}.part")
  file(WRITE "${source}" "${source_text}\n")
  execute_process(COMMAND "${FORGE}" --check "${source}"
    RESULT_VARIABLE check_rc OUTPUT_VARIABLE check_out ERROR_VARIABLE check_err TIMEOUT 10)
  if(NOT "${check_rc}" STREQUAL "2" OR NOT "${check_out}" STREQUAL "" OR "${check_err}" STREQUAL "")
    message(FATAL_ERROR "unmarked await check ${suspension_id}: ${check_rc} [${check_out}] [${check_err}]")
  endif()
  execute_process(COMMAND "${FORGE}" "${source}" -o "${cpp}"
    RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 10)
  if(NOT "${rc}" STREQUAL "2" OR NOT "${out}" STREQUAL "" OR "${err}" STREQUAL "" OR EXISTS "${cpp}" OR EXISTS "${cpp}.part")
    message(FATAL_ERROR "unmarked await emit ${suspension_id}: ${rc} [${out}] [${err}]")
  endif()
endforeach()
message(STATUS "FORGE_SUSPENSION_ADMISSION_PASS negative=4 check_and_emit=8 marked_positive=NOT_EXECUTED")
