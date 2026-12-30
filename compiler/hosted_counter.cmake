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
counter_source(stdlib/core/counter_math.atto 656ca62fe419e11c2462f02d83765520ebc5ae21d95f826962971c39b82b5f5a)
counter_source(stdlib/std/sharded_counter.atto 59a520a87bd3b376e2d8faa85f287409e77e1d04818b61f64a903c04e8be1f0e)
counter_source(shared/counter_v1/mod.rs e6a664fce3c0d5d64834316ae99f8a4b5ee7a13e89cae50dff815bda471b8dd3)
counter_source(shared/counter_v1/runtime.rs b51dc561e689e843a16c51fa1fdf159d6afca17b4a286617fc19534aaf8bb747)
counter_source(shared/counter_v1/interpreter.rs bb6be27e92c2cf62fbcba15dbf93d3d1acfcd62f6048ffa52d35c23f63d90901)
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
