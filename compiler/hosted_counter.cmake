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
counter_source(stdlib/core/counter_math.atto a2e765e87ccaf2d3bf91ee9de67b928c6f95b93c0a48c0307f7ed96619e4e8e7)
counter_source(stdlib/std/sharded_counter.atto bdc66a4e768803b3ee3ec66923ab76fcc72e7de09bbeb195208cb5f704a00339)
counter_source(shared/counter_v1/mod.rs da4334f551bb2fc23de31ed3f040ff998791dc64ef4c82a04a9b55d8a7e2af35)
counter_source(shared/counter_v1/runtime.rs 321d5a99680b4944bd3ed3babef4484f778dfa8df66c15e6e974c67ee3eec12c)
counter_source(shared/counter_v1/interpreter.rs d3d0331b639ab56c3f7b45e5100d7a2bc626396e301b0cb5de2e14df31fe3008)
set(counter_archive "${CMAKE_CURRENT_BINARY_DIR}/libforge_counter_frontend.a")
add_custom_command(OUTPUT "${counter_archive}"
  COMMAND "${ATTO_COUNTER_RUSTC}" --edition=2024 --crate-type=staticlib -Dwarnings -O
    "${CMAKE_CURRENT_SOURCE_DIR}/compiler/hosted_counter.rs" -o "${counter_archive}"
  DEPENDS compiler/hosted_counter.rs ${counter_inputs} VERBATIM)
add_custom_target(forge_counter_frontend DEPENDS "${counter_archive}")
add_dependencies(oresforge forge_counter_frontend)
target_sources(oresforge PRIVATE compiler/hosted_counter.cpp)
target_compile_definitions(oresforge PRIVATE ATTO_FORGE_HOSTED_COUNTER=1)
target_include_directories(oresforge PRIVATE include)
target_link_libraries(oresforge PRIVATE "${counter_archive}" Threads::Threads ${CMAKE_DL_LIBS} m)

if(BUILD_TESTING)
  set(counter_contract "${CMAKE_CURRENT_BINARY_DIR}/forge_counter_contract")
  add_test(NAME build_forge_counter_contract
    COMMAND "${ATTO_COUNTER_RUSTC}" --edition=2024 -Dwarnings --test
      "${CMAKE_CURRENT_SOURCE_DIR}/shared/counter_v1/cli_tests.rs" -o "${counter_contract}")
  set_tests_properties(build_forge_counter_contract PROPERTIES FIXTURES_SETUP forge_counter_contract)
  add_test(NAME forge_counter_guest
    COMMAND "${CMAKE_COMMAND}" -E env "COUNTER_COMPILER=$<TARGET_FILE:oresforge>" "${counter_contract}")
  set_tests_properties(forge_counter_guest PROPERTIES FIXTURES_REQUIRED forge_counter_contract TIMEOUT 60)
endif()
