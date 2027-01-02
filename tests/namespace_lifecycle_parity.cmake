# Standalone Forge has neither manifest-owned module linking nor once-only init.
# All refusal checks run before scalar IR/asm publication.
if(NOT DEFINED COMPILER OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "COMPILER and WORK_DIR are required")
endif()
file(MAKE_DIRECTORY "${WORK_DIR}")
function(reject_case mode label source diagnostic)
  set(path "${WORK_DIR}/${label}.ores")
  file(WRITE "${path}" "${source}")
  execute_process(COMMAND "${COMPILER}" "${mode}" "${path}"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 15)
  if(NOT status STREQUAL "1" OR NOT stdout STREQUAL "")
    message(FATAL_ERROR "${label} admitted or emitted output")
  endif()
  string(FIND "${stderr}" "${diagnostic}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "${label} expected ${diagnostic}, got ${stderr}")
  endif()
endfunction()
reject_case(ir namespace-import
  "import namespace billing as payments from \"checkout\";\nfnc main():int{return 42;}\n"
  "source imports require verified module graph lowering")
reject_case(ir lifecycle-init
  "fnc init():int{return 1;}\nfnc main():int{return 42;}\n"
  "once-only reachable initialization lowering")
reject_case(run-calls lifecycle-native-calls
  "fnc init():int{return 1;}\nfnc main():int{return 42;}\n"
  "once-only reachable initialization lowering")

file(WRITE "${WORK_DIR}/unreferenced.ores"
  "fnc init():int{return 999;}\nfnc main():int{return 1;}\n")
file(WRITE "${WORK_DIR}/main.ores" "fnc main():int{return 42;}\n")
execute_process(COMMAND "${COMPILER}" run "${WORK_DIR}/main.ores"
  RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 15)
if(NOT status EQUAL 0 OR NOT stdout STREQUAL "42\n")
  message(FATAL_ERROR "unreferenced source altered scalar Forge run: ${stderr}")
endif()

# An explicit manifest enables one pure scalar dependency. The standalone
# checks above must still decline imports without any project authority.
set(project "${WORK_DIR}/scalar-project")
file(MAKE_DIRECTORY "${project}/lib")
file(WRITE "${project}/.ores.pkg.toml" "schema_version = \"1\"\n")
file(WRITE "${project}/lib/answer.ores" "pub fnc answer():int{return 7;}\n")
file(WRITE "${project}/lib/answer.atto" "pub fnc answer():int{return 42;}\n")
function(scalar_case suffix path expected)
  file(WRITE "${project}/entry.${suffix}"
    "import fnc answer from ${path};\npub fnc main():int{return answer();}\n")
  execute_process(COMMAND "${COMPILER}" run-project-scalar-v1 "${project}" "+/entry.${suffix}"
    RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr TIMEOUT 10)
  if(expected STREQUAL "reject")
    if(NOT status STREQUAL "1" OR NOT stdout STREQUAL "" OR stderr STREQUAL "")
      message(FATAL_ERROR "invalid project accepted: ${path} ${stdout} ${stderr}")
    endif()
  elseif(NOT status STREQUAL "0" OR NOT stdout STREQUAL "${expected}\n" OR NOT stderr STREQUAL "")
    message(FATAL_ERROR "wrong project target: ${path} ${stdout} ${stderr}")
  endif()
endfunction()
scalar_case(atto "'+/lib/answer'" 42)
scalar_case(atto "\"./lib/answer\"" 42)
scalar_case(ores "'+/lib/answer'" 7)
scalar_case(ores "'./lib/answer'" 7)
scalar_case(atto "'./lib/answer.ores'" 7)
scalar_case(atto "'../main.ores'" reject)
scalar_case(atto "'+/entry.atto'" reject)
file(WRITE "${project}/lib/answer.atto" "fnc answer():int{return 3;}\n")
scalar_case(atto "'./lib/answer'" reject)
file(WRITE "${project}/lib/answer.atto" "pub fnc other():int{return 3;}\n")
scalar_case(atto "'./lib/answer'" reject)
file(WRITE "${project}/lib/answer.atto" "pub fnc answer():int{return main();}\n")
scalar_case(atto "'./lib/answer'" reject)
file(REMOVE "${project}/lib/answer.atto")
scalar_case(atto "'./lib/answer'" reject)
scalar_case(atto "'+/lib/answer'" reject)
