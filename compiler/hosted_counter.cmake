# Rust 2024 builds the same closed checker used by Cranelift. Preserve
# C++-only and cross builds with the existing import-denial behavior.
find_program(ATTO_COUNTER_RUSTC rustc)
set(_counter_default OFF)
if(ATTO_COUNTER_RUSTC AND UNIX AND NOT CMAKE_CROSSCOMPILING)
  execute_process(COMMAND "${ATTO_COUNTER_RUSTC}" --version OUTPUT_VARIABLE _rust_version)
  if(_rust_version MATCHES "rustc ([0-9.]+)" AND CMAKE_MATCH_1 VERSION_GREATER_EQUAL "1.88")
    set(_counter_default ON)
  endif()
endif()
option(ATTO_FORGE_HOSTED_COUNTER "Build the shared hosted counter frontend" ${_counter_default})
if(NOT ATTO_FORGE_HOSTED_COUNTER)
  return()
endif()
if(NOT _counter_default)
  message(FATAL_ERROR "ATTO_FORGE_HOSTED_COUNTER requires native Unix and Rust >=1.88")
endif()

function(counter_source path digest)
  set(src "${CMAKE_CURRENT_SOURCE_DIR}/${path}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${src}")
  file(SHA256 "${src}" actual)
  if(NOT actual STREQUAL digest)
    message(FATAL_ERROR "Shared counter source drift in ${path}")
  endif()
  set(counter_inputs ${counter_inputs} "${src}" PARENT_SCOPE)
endfunction()
counter_source(stdlib/core/counter_math.atto cc9233830cfd37233de2db34104e47cd265de8493b59a1eb7aca00aebf03fad7)
counter_source(stdlib/std/sharded_counter.atto 4d421ffcb13b456e9973a148467cdf57622062c134007bfad9543451f58b96eb)
counter_source(shared/counter_v1/mod.rs 6ac3eb6ecfc1766a57292ab1f25de381154959eecff19bb720c1d1a298d42e7b)
counter_source(shared/counter_v1/runtime.rs b51dc561e689e843a16c51fa1fdf159d6afca17b4a286617fc19534aaf8bb747)
counter_source(shared/counter_v1/interpreter.rs bb6be27e92c2cf62fbcba15dbf93d3d1acfcd62f6048ffa52d35c23f63d90901)
set(counter_archive "${CMAKE_CURRENT_BINARY_DIR}/libforge_counter_frontend.a")
add_custom_command(OUTPUT "${counter_archive}"
  COMMAND "${ATTO_COUNTER_RUSTC}" --edition=2024 --crate-type=staticlib -Dwarnings -O
    "${CMAKE_CURRENT_SOURCE_DIR}/compiler/hosted_counter.rs" -o "${counter_archive}"
  DEPENDS compiler/hosted_counter.rs compiler/counter_cells.rs compiler/counter_emit.rs
          ${counter_inputs} VERBATIM)
add_custom_target(forge_counter_frontend DEPENDS "${counter_archive}")
add_dependencies(oresforge forge_counter_frontend)
add_library(forge_counter_cells STATIC compiler/hosted_counter.cpp)
target_compile_features(forge_counter_cells PRIVATE cxx_std_20)
target_include_directories(forge_counter_cells PRIVATE include)
target_compile_definitions(oresforge PRIVATE ATTO_FORGE_HOSTED_COUNTER=1)
target_include_directories(oresforge PRIVATE include)
target_link_libraries(oresforge PRIVATE "${counter_archive}" forge_counter_cells Threads::Threads ${CMAKE_DL_LIBS} m)

# A separate rlib bundles the cell archive and scoped scheduler. Compiled
# programs do not link the CLI or the register interpreter.
set(counter_rlib "${CMAKE_CURRENT_BINARY_DIR}/libforge_counter_runtime.rlib")
set(counter_stdlib stdc++)
if(APPLE OR "c++" IN_LIST CMAKE_CXX_IMPLICIT_LINK_LIBRARIES)
  set(counter_stdlib c++)
endif()
add_custom_command(OUTPUT "${counter_rlib}"
  COMMAND "${ATTO_COUNTER_RUSTC}" --edition=2024 --crate-type=rlib --crate-name forge_counter_runtime
    -Dwarnings -O "${CMAKE_CURRENT_SOURCE_DIR}/compiler/counter_runtime.rs"
    "-Lnative=$<TARGET_FILE_DIR:forge_counter_cells>" -lstatic=forge_counter_cells
    "-ldylib=${counter_stdlib}" -o "${counter_rlib}"
  DEPENDS compiler/counter_runtime.rs compiler/counter_cells.rs forge_counter_cells
          ${counter_inputs} VERBATIM)
add_custom_target(forge_counter_runtime DEPENDS "${counter_rlib}")
add_dependencies(oresforge forge_counter_runtime)

if(BUILD_TESTING)
  set(counter_contract "${CMAKE_CURRENT_BINARY_DIR}/forge_counter_contract")
  add_test(NAME build_forge_counter_contract
    COMMAND "${ATTO_COUNTER_RUSTC}" --edition=2024 -Dwarnings --test
      "${CMAKE_CURRENT_SOURCE_DIR}/shared/counter_v1/cli_tests.rs" -o "${counter_contract}")
  set_tests_properties(build_forge_counter_contract PROPERTIES FIXTURES_SETUP forge_counter_contract)
  add_test(NAME forge_counter_guest
    COMMAND "${CMAKE_COMMAND}" -E env "COUNTER_COMPILER=$<TARGET_FILE:oresforge>" "${counter_contract}")
  # This single test launches a separate CLI process for every check, IR
  # dump and run, including the negative corpus in each of the three modes.
  set_tests_properties(forge_counter_guest PROPERTIES FIXTURES_REQUIRED forge_counter_contract TIMEOUT 300)
  set(counter_native_test "${CMAKE_CURRENT_BINARY_DIR}/forge_counter_native_test")
  add_test(NAME build_forge_counter_native
    COMMAND "${ATTO_COUNTER_RUSTC}" --edition=2024 -Dwarnings
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/hosted_counter_native.rs" -o "${counter_native_test}")
  set_tests_properties(build_forge_counter_native PROPERTIES FIXTURES_SETUP counter_native)
  add_test(NAME forge_counter_native
    COMMAND "${counter_native_test}" "$<TARGET_FILE:oresforge>" "${ATTO_COUNTER_RUSTC}"
      "${counter_rlib}" "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/sharded-counter")
  set_tests_properties(forge_counter_native PROPERTIES FIXTURES_REQUIRED counter_native TIMEOUT 300)
endif()
