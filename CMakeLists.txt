cmake_minimum_required(VERSION 3.20)
project(OresForge VERSION 0.1.0 LANGUAGES CXX)
# Use the matching C frontend for mixed-language native tests unless the
# caller supplied a C compiler or a cross toolchain. Avoid loading GCC and
# Clang sanitizer runtimes into one executable.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING AND
   NOT CMAKE_C_COMPILER AND "$ENV{CC}" STREQUAL "" AND NOT CMAKE_TOOLCHAIN_FILE)
  get_filename_component(_forge_cxx_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
  get_filename_component(_forge_cxx_name "${CMAKE_CXX_COMPILER}" NAME)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    string(REPLACE "clang++" "clang" _forge_cc_name "${_forge_cxx_name}")
    set(_forge_cc_fallback clang)
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    string(REPLACE "g++" "gcc" _forge_cc_name "${_forge_cxx_name}")
    set(_forge_cc_fallback gcc)
  endif()
  if(DEFINED _forge_cc_fallback)
    if(_forge_cc_name STREQUAL _forge_cxx_name)
      set(_forge_cc_name "${_forge_cc_fallback}")
    endif()
    find_program(_forge_matched_cc NAMES "${_forge_cc_name}" "${_forge_cc_fallback}"
      HINTS "${_forge_cxx_dir}" NO_DEFAULT_PATH)
    if(_forge_matched_cc)
      set(CMAKE_C_COMPILER "${_forge_matched_cc}" CACHE FILEPATH "Matching C compiler")
    endif()
  endif()
endif()
enable_language(C)
option(ORESFORGE_FUZZ "Build Clang libFuzzer target" OFF)
add_library(oresforge_core STATIC compiler/frontend.cpp compiler/ir.cpp compiler/call_native.cpp codegen/native.cpp runtime/actor.cpp runtime/generator_frame.cpp jit/tiered.cpp)
target_include_directories(oresforge_core PUBLIC . PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(oresforge_core PUBLIC cxx_std_20)
# Actor-private native heap and logical frame stack from Forge #101 + #207.
# Keep the established current-main compiler, mailbox and tenant targets.
find_package(Threads REQUIRED)
add_library(oresforge_actor_arena STATIC runtime/arena/ActorArena.c)
target_include_directories(oresforge_actor_arena PUBLIC runtime/arena)
target_compile_features(oresforge_actor_arena PRIVATE c_std_11)
add_library(oresforge_scalar_actor STATIC
  runtime/scalar_actor.cpp runtime/arena/ActorOwnedI64Heap.c)
target_include_directories(oresforge_scalar_actor PUBLIC . runtime/arena)
target_compile_features(oresforge_scalar_actor PRIVATE c_std_11 PUBLIC cxx_std_20)
target_link_libraries(oresforge_scalar_actor PUBLIC Threads::Threads)
# Source-compiled scalar actor slice. Legacy actor syntax remains fail-closed.
add_library(oresforge_actor_compiler STATIC compiler/actor_subset.cpp)
target_include_directories(oresforge_actor_compiler PUBLIC .)
target_compile_features(oresforge_actor_compiler PUBLIC cxx_std_20)
target_link_libraries(oresforge_actor_compiler PUBLIC oresforge_scalar_actor oresforge_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(oresforge_actor_compiler PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(oresforge_actor_arena PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(oresforge_core PRIVATE -Wall -Wextra -Wconversion)
endif()
add_executable(oresforge compiler/main.cpp)
target_compile_definitions(oresforge PRIVATE ATTO_FORGE_BUILD_VERSION="${PROJECT_VERSION}")
target_link_libraries(oresforge PRIVATE oresforge_core oresforge_actor_compiler)
# Build-tree compatibility alias: reuse the exact existing binary.
# Not an install rule, separate compiler, or generic attoc dispatcher.
add_custom_target(attoc-forge-cli
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/atto-cli/$<CONFIG>"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:oresforge>"
          "${CMAKE_CURRENT_BINARY_DIR}/atto-cli/$<CONFIG>/attoc-forge${CMAKE_EXECUTABLE_SUFFIX}"
  DEPENDS oresforge VERBATIM)
include(CTest)
add_custom_target(attoc-forge-cli-test
  COMMAND "${CMAKE_COMMAND}" "-DLEGACY=$<TARGET_FILE:oresforge>"
          "-DCANONICAL=${CMAKE_CURRENT_BINARY_DIR}/atto-cli/$<CONFIG>/attoc-forge${CMAKE_EXECUTABLE_SUFFIX}"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/verification/cli_alias_v1.cmake"
  DEPENDS attoc-forge-cli VERBATIM)
if(BUILD_TESTING)
  # Real source -> verified Forge callable IR -> direct native x86_64 call
  # admission. Separate from arbitrary nominal/trait/actor dispatch.
  add_executable(oresforge_static_dispatch_aot_verifier
    verification/static_dispatch_aot_test.cpp)
  target_link_libraries(oresforge_static_dispatch_aot_verifier PRIVATE oresforge_core)
  target_compile_features(oresforge_static_dispatch_aot_verifier PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_static_dispatch_aot_verifier PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME oresforge_static_dispatch_aot_source_and_ir
    COMMAND oresforge_static_dispatch_aot_verifier
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/static-dispatch/direct-42.atto")
  set_tests_properties(oresforge_static_dispatch_aot_source_and_ir
    PROPERTIES TIMEOUT 20)

  # Real .atto -> callable IR -> x86_64 SysV assembly -> linked/executed
  # native guests at O0 and O2. Linux-only signal assertions are deliberate.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
     CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$" AND
     CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_test(NAME oresforge_static_dispatch_aot_compiled_native_guests
      COMMAND "${CMAKE_COMMAND}"
        "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DVERIFIER=$<TARGET_FILE:oresforge_static_dispatch_aot_verifier>"
        "-DCXX=${CMAKE_CXX_COMPILER}"
        "-DHOST_ARCH=${CMAKE_SYSTEM_PROCESSOR}"
        "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/static-dispatch-native-guests"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/verification/static_dispatch_native_guests.cmake")
    set_tests_properties(oresforge_static_dispatch_aot_compiled_native_guests
      PROPERTIES TIMEOUT 180)
  endif()

  add_executable(oresforge_decimal_separator_parity tests/bootstrap_decimal_separator_parity.cpp)
  target_link_libraries(oresforge_decimal_separator_parity PRIVATE oresforge_core)
  target_include_directories(oresforge_decimal_separator_parity PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
  add_test(NAME forge_bootstrap_decimal_separator_parity COMMAND oresforge_decimal_separator_parity)
endif()
if(BUILD_TESTING)
  add_executable(oresforge_callable_metadata_plan_v1_host_test tests/callable_metadata_plan_v1_test.cpp)
  target_compile_features(oresforge_callable_metadata_plan_v1_host_test PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_callable_metadata_plan_v1_host_test PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_callable_metadata_plan_v1_host_only COMMAND oresforge_callable_metadata_plan_v1_host_test)
  add_executable(oresforge_callable_effect_spelling_v1_test tests/callable_effect_spelling_v1_test.cpp)
  target_include_directories(oresforge_callable_effect_spelling_v1_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_features(oresforge_callable_effect_spelling_v1_test PRIVATE cxx_std_20)
  add_test(NAME forge_callable_effect_spelling_v1_host_only COMMAND oresforge_callable_effect_spelling_v1_test)
  set_tests_properties(forge_callable_effect_spelling_v1_host_only PROPERTIES TIMEOUT 60 LABELS "host-only;formal")
  add_executable(oresforge_callable_effect_mixed_v1_test tests/callable_effect_mixed_v1_test.cpp)
  target_include_directories(oresforge_callable_effect_mixed_v1_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_features(oresforge_callable_effect_mixed_v1_test PRIVATE cxx_std_20)
  add_test(NAME forge_callable_effect_mixed_v1_host_only COMMAND oresforge_callable_effect_mixed_v1_test)
  set_tests_properties(forge_callable_effect_mixed_v1_host_only PROPERTIES TIMEOUT 120 LABELS "host-only;formal")
  set_tests_properties(forge_callable_metadata_plan_v1_host_only PROPERTIES TIMEOUT 20 LABELS "host-only;callable-metadata")
  add_executable(oresforge_callable_metadata_plan_v1_host_test_capacity tests/callable_metadata_plan_capacity_v1_test.cpp)
  target_compile_features(oresforge_callable_metadata_plan_v1_host_test_capacity PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_callable_metadata_plan_v1_host_test_capacity PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_callable_metadata_plan_v1_host_only_capacity COMMAND oresforge_callable_metadata_plan_v1_host_test_capacity)
  set_tests_properties(forge_callable_metadata_plan_v1_host_only_capacity PROPERTIES TIMEOUT 20 LABELS "host-only;callable-metadata")
  add_executable(oresforge_callable_static_wrapper_v1_host_test tests/callable_static_wrapper_v1_test.cpp)
  target_compile_features(oresforge_callable_static_wrapper_v1_host_test PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_callable_static_wrapper_v1_host_test PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_callable_static_wrapper_v1_host_test COMMAND oresforge_callable_static_wrapper_v1_host_test)
  set_tests_properties(oresforge_callable_static_wrapper_v1_host_test PROPERTIES TIMEOUT 20 LABELS "host-only;callable-metadata")
endif()
if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$" AND NOT CMAKE_CROSSCOMPILING)
    add_test(NAME forge_machine_consume_v1 COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/shared/state_machine_v1/consume_test.py" "$<TARGET_FILE:oresforge>")
  endif()
  add_executable(forge_machine_session_v1 verification/machine_session_v1.cpp)
  target_link_libraries(forge_machine_session_v1 PRIVATE oresforge_core Threads::Threads)
  target_compile_features(forge_machine_session_v1 PRIVATE cxx_std_20)
  target_include_directories(forge_machine_session_v1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME forge_machine_session_v1 COMMAND forge_machine_session_v1 "${CMAKE_CURRENT_SOURCE_DIR}/shared/state_machine_v1/consume.atto")
  add_test(NAME forge_machine_graph_v1 COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/shared/state_machine_v1/check.py" "$<TARGET_FILE:oresforge>")
  add_test(NAME forge_index_declarations_v1 COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/index_declarations_v1.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_index_declarations_v1 PROPERTIES TIMEOUT 120 LABELS "host-only;compiler-native")
  add_test(NAME forge_index_cfg_call_v1 COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/index_cfg_call_v1.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_index_cfg_call_v1 PROPERTIES TIMEOUT 120 LABELS "host-only;compiler-native")
  add_test(NAME forge_callable_methods_and_void COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/callable_methods_and_void.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_callable_methods_and_void PROPERTIES TIMEOUT 180 LABELS "compiler-native")
  add_test(NAME forge_index_declarations_adapter_v1 COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/test_index_declarations_v1.py" --compiler "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_index_declarations_adapter_v1 PROPERTIES TIMEOUT 120 LABELS "host-only;compiler-native")
  # Independent native logical-unit refinement, including malformed byte input.
  add_executable(oresforge_index_unit_oracle_driver verification/index_unit_oracle_driver.cpp)
  target_include_directories(oresforge_index_unit_oracle_driver PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_index_unit_oracle_driver PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_index_unit_oracle_driver PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_index_unit_native_oracle_v1 COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/index_unit_native_oracle.py" "$<TARGET_FILE:oresforge_index_unit_oracle_driver>")
  add_test(NAME forge_index_unit_native_oracle_optimized_v1 COMMAND "${Python3_EXECUTABLE}" -O "${CMAKE_CURRENT_SOURCE_DIR}/verification/index_unit_native_oracle.py" "$<TARGET_FILE:oresforge_index_unit_oracle_driver>")
  set_tests_properties(forge_index_unit_native_oracle_v1 forge_index_unit_native_oracle_optimized_v1 PROPERTIES TIMEOUT 120 LABELS "host-only;compiler-native;finite-refinement")
endif()
if(BUILD_TESTING)
  add_executable(oresforge_coverage_cohort_v1 verification/coverage_cohort_v1_test.cpp)
  target_include_directories(oresforge_coverage_cohort_v1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/runtime")
  target_compile_features(oresforge_coverage_cohort_v1 PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_coverage_cohort_v1 PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_coverage_cohort_v1_host_only COMMAND oresforge_coverage_cohort_v1)
  set_tests_properties(forge_coverage_cohort_v1_host_only PROPERTIES TIMEOUT 20 LABELS "host-only;coverage")
endif()
if(BUILD_TESTING)
  add_executable(oresforge_coverage_actor_roster_v1 verification/coverage_actor_roster_v1_test.cpp)
  target_include_directories(oresforge_coverage_actor_roster_v1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_coverage_actor_roster_v1 PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_coverage_actor_roster_v1 PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_coverage_actor_roster_v1_host_only COMMAND oresforge_coverage_actor_roster_v1)
  set_tests_properties(forge_coverage_actor_roster_v1_host_only PROPERTIES TIMEOUT 20)
  add_executable(oresforge_coverage_lifecycle_policy verification/coverage_scheduler_lifecycle_policy_test.cpp)
  target_include_directories(oresforge_coverage_lifecycle_policy PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_coverage_lifecycle_policy PRIVATE cxx_std_20)
  add_test(NAME forge_coverage_lifecycle_policy_host_only COMMAND oresforge_coverage_lifecycle_policy)
  set_tests_properties(forge_coverage_lifecycle_policy_host_only PROPERTIES TIMEOUT 20)
endif()
# Graph-local host verification only; not a guest or compiler-lowering test.
if(BUILD_TESTING)
  add_executable(oresforge_flat_machine_table_v1_test tests/flat_machine_table_v1_test.cpp)
  target_include_directories(oresforge_flat_machine_table_v1_test PRIVATE compiler)
  target_compile_features(oresforge_flat_machine_table_v1_test PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_flat_machine_table_v1_test PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME forge_flat_machine_table_v1_host_only COMMAND oresforge_flat_machine_table_v1_test)
  set_tests_properties(forge_flat_machine_table_v1_host_only PROPERTIES TIMEOUT 15 LABELS "host-only;machine-inspection")
endif()
# Isolated native host reference only; no compiler/guest support promotion.
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  find_package(Threads REQUIRED)
  add_executable(oresforge_fixed_pool_host_reference
    verification/fixed-pool/fixed_buffer_reuse_prototype_test.cpp)
  target_include_directories(oresforge_fixed_pool_host_reference PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixed-pool")
  target_compile_features(oresforge_fixed_pool_host_reference PRIVATE cxx_std_20)
  target_link_libraries(oresforge_fixed_pool_host_reference PRIVATE Threads::Threads)
  target_compile_options(oresforge_fixed_pool_host_reference PRIVATE -Wall -Wextra -Werror)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # The test intentionally pairs overridden new/delete with malloc/free.
    target_compile_options(oresforge_fixed_pool_host_reference PRIVATE -Wno-mismatched-new-delete)
  endif()
  add_test(NAME forge_fixed_pool_host_reference COMMAND oresforge_fixed_pool_host_reference)
  set_tests_properties(forge_fixed_pool_host_reference PROPERTIES TIMEOUT 180 LABELS "host-only;experimental")
endif()
option(ORESFORGE_EXPERIMENTAL_STAGE0_NATIVE_TESTS "Enable legacy scalar actor source-to-native witness (not production actor support)" OFF)
if(BUILD_TESTING AND ORESFORGE_EXPERIMENTAL_STAGE0_NATIVE_TESTS)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Stage-0 native actor witness currently requires Linux")
  endif()
  enable_language(C)
  if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" OR NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    message(FATAL_ERROR "Stage-0 native actor witness requires GCC or Clang")
  endif()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME forge_supervised_scalar_v1
    COMMAND "${CMAKE_COMMAND}" -E env "CC=${CMAKE_C_COMPILER}" "CXX=${CMAKE_CXX_COMPILER}"
      sh "${CMAKE_CURRENT_SOURCE_DIR}/verification/supervised_scalar_test.sh")
  set_tests_properties(forge_supervised_scalar_v1 PROPERTIES
    TIMEOUT 300 LABELS "experimental;compiled-guest;supervised")
  add_test(NAME forge_actor_api_v1
    COMMAND "${CMAKE_COMMAND}" -E env "CC=${CMAKE_C_COMPILER}" "CXX=${CMAKE_CXX_COMPILER}"
      sh "${CMAKE_CURRENT_SOURCE_DIR}/verification/actor_api_v1_test.sh")
  set_tests_properties(forge_actor_api_v1 PROPERTIES
    TIMEOUT 300 LABELS "experimental;compiled-guest;request-reply")
  add_test(NAME forge_stage0_compiled_native_actor
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/scalar_actor_stage0_native.py"
      --cc "${CMAKE_C_COMPILER}" --cxx "${CMAKE_CXX_COMPILER}")
  set_tests_properties(forge_stage0_compiled_native_actor PROPERTIES
    TIMEOUT 180 LABELS "experimental;compiled-guest;legacy-syntax")
endif()
if(BUILD_TESTING)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    add_test(NAME forge_scalar_early_return_native
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/verification/scalar_early_return_native.sh"
        "$<TARGET_FILE:oresforge>" "${CMAKE_CXX_COMPILER}")
    set_tests_properties(forge_scalar_early_return_native PROPERTIES TIMEOUT 60)
    add_test(NAME forge_trap_option_status_native
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/verification/trap_option_status_native.sh"
        "$<TARGET_FILE:oresforge>" "${CMAKE_CXX_COMPILER}")
    set_tests_properties(forge_trap_option_status_native PROPERTIES TIMEOUT 120 LABELS "compiled-guest")
  endif()
  # This executes the REAL Forge compiler frontend on the backend-owned Atto
  # module and refuses a false-positive class/time compiler admission.
  add_executable(oresforge_std_time_frontend_admission_test
    tests/std_time_frontend_admission_test.cpp)
  target_include_directories(oresforge_std_time_frontend_admission_test PRIVATE .)
  target_link_libraries(oresforge_std_time_frontend_admission_test PRIVATE oresforge_core)
  target_compile_features(oresforge_std_time_frontend_admission_test PRIVATE cxx_std_20)
  add_test(NAME forge_std_time_frontend_admission
    COMMAND oresforge_std_time_frontend_admission_test)
  set_tests_properties(forge_std_time_frontend_admission PROPERTIES
    TIMEOUT 15 WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
  # All Forge source frontends must deny raw ESC and DEL before lowering.
  # This adds execution coverage; source admission already resides in main.
  add_executable(oresforge_source_control_admission_test
    tests/source_control_admission_test.cpp)
  target_include_directories(oresforge_source_control_admission_test PRIVATE .)
  target_link_libraries(oresforge_source_control_admission_test PRIVATE oresforge_core)
  target_compile_features(oresforge_source_control_admission_test PRIVATE cxx_std_20)
  add_test(NAME forge_source_terminal_control_admission
    COMMAND oresforge_source_control_admission_test)
  set_tests_properties(forge_source_terminal_control_admission PROPERTIES TIMEOUT 15)
  # Fail-closed typed Topic publish denial on all Forge native source frontends.
  # No native Topic ABI or compiled guest feature support is claimed.
  add_executable(oresforge_topic_publish_source_gate_test
    tests/topic_publish_source_gate_test.cpp)
  target_include_directories(oresforge_topic_publish_source_gate_test PRIVATE .)
  target_link_libraries(oresforge_topic_publish_source_gate_test PRIVATE oresforge_core)
  target_compile_features(oresforge_topic_publish_source_gate_test PRIVATE cxx_std_20)
  add_test(NAME forge_topic_publish_alias_no_artifact
    COMMAND oresforge_topic_publish_source_gate_test
      "${CMAKE_CURRENT_SOURCE_DIR}/contracts/atto-ensemble-v1/canonical-unlowered-try-publish.atto")
  set_tests_properties(forge_topic_publish_alias_no_artifact PROPERTIES TIMEOUT 15)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  # CONTROL-plane ABI is separate from the existing actor offset8+1 codec.
  # This is a host bit-layout oracle, NOT compiled Atto guest support.
  add_executable(oresforge_control_ref32_codec_tests tests/control_ref32_codec_v1_test.cpp)
  target_include_directories(oresforge_control_ref32_codec_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_control_ref32_codec_tests PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_control_ref32_codec_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_control_ref32_codec_host_only COMMAND oresforge_control_ref32_codec_tests)
  # Native HOST-ONLY actor-private heaps + per-incarnation logical frames.
  add_executable(oresforge_actor_c_arena_tests verification/actor_arena.cpp)
  target_link_libraries(oresforge_actor_c_arena_tests PRIVATE oresforge_actor_arena Threads::Threads)
  target_compile_features(oresforge_actor_c_arena_tests PRIVATE cxx_std_20)
  add_test(NAME oresforge_actor_arena_persistent_scratch COMMAND oresforge_actor_c_arena_tests)
  add_executable(oresforge_scalar_actor_tests verification/scalar_actor.cpp)
  target_link_libraries(oresforge_scalar_actor_tests PRIVATE oresforge_scalar_actor)
  add_test(NAME oresforge_scalar_actor_heap_and_turns COMMAND oresforge_scalar_actor_tests)
  add_executable(oresforge_scalar_heap_safety_tests verification/scalar_heap_safety.cpp)
  target_link_libraries(oresforge_scalar_heap_safety_tests PRIVATE oresforge_scalar_actor)
  add_test(NAME oresforge_scalar_heap_safety COMMAND oresforge_scalar_heap_safety_tests)
  # Existing Forge #207 stack and callback tests: byte-identical blob reuse.
  add_executable(oresforge_scalar_actor_frames_tests
    verification/scalar_actor_frames.cpp)
  target_link_libraries(oresforge_scalar_actor_frames_tests PRIVATE oresforge_scalar_actor)
  target_compile_features(oresforge_scalar_actor_frames_tests PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # oresforge_actor_frames_tests is defined (with -Werror) by main's block below.
    foreach(actor_frames_test IN ITEMS oresforge_scalar_actor_frames_tests)
      target_compile_options(${actor_frames_test} PRIVATE
        -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endforeach()
  endif()
  add_test(NAME oresforge_actor_heap_frame_bridge_host
    COMMAND oresforge_scalar_actor_frames_tests)
  # Source-compiled .atto scalar actor handler, not AOT machine code.
  add_executable(oresforge_actor_compiled_source_tests verification/actor_compiled_source.cpp)
  target_link_libraries(oresforge_actor_compiled_source_tests PRIVATE oresforge_actor_compiler Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_compiled_source_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME forge_actor_compiled_source_handler COMMAND oresforge_actor_compiled_source_tests)
  set_tests_properties(forge_actor_compiled_source_handler PROPERTIES TIMEOUT 40 LABELS "source-compiler;actor-handler;no-spawn")
  add_test(NAME forge_actor_source_spawn_reply
    COMMAND oresforge run-actor-main
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixtures/actor_main_two_instances.atto")
  set_tests_properties(forge_actor_source_spawn_reply PROPERTIES
    PASS_REGULAR_EXPRESSION "^42\n?$" TIMEOUT 20
    LABELS "source-compiler;actor-spawn-sync-v0")
  add_test(NAME forge_actor_source_recursive_reply
    COMMAND oresforge run-actor-main
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixtures/actor_main_recursion.atto")
  set_tests_properties(forge_actor_source_recursive_reply PROPERTIES
    PASS_REGULAR_EXPRESSION "^5\n?$" TIMEOUT 20
    LABELS "source-compiler;actor-spawn-sync-v0")
  add_test(NAME forge_actor_compiler_cli_fail_closed
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/actor_compiler_cli.py"
    "$<TARGET_FILE:oresforge>" "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixtures/actor_counter.atto"
    "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixtures/actor_countdown.atto"
    "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixtures/actor_main_two_instances.atto"
    "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixtures/actor_main_recursion.atto")
  set_tests_properties(forge_actor_compiler_cli_fail_closed PROPERTIES TIMEOUT 60 LABELS "source-compiler;actor-denials;no-native-asm")
  # Mainline mailbox-generation fenced queued actor transport. Native host
  # pump only; source-level async Future/suspension is not implemented.
  add_executable(oresforge_actor_queued_delivery_tests
    verification/actor_queued_delivery.cpp)
  target_link_libraries(oresforge_actor_queued_delivery_tests PRIVATE
    oresforge_actor_compiler Threads::Threads)
  target_compile_features(oresforge_actor_queued_delivery_tests PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_queued_delivery_tests PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME forge_actor_queued_mailbox_incarnation
    COMMAND oresforge_actor_queued_delivery_tests)
  set_tests_properties(forge_actor_queued_mailbox_incarnation PROPERTIES
    TIMEOUT 40 LABELS "source-compiler;actor-mailbox;host-pump;no-async")
  # Iterative, bounded actor call lowering uses actor-owned frames, not C++ recursion.
  add_executable(oresforge_actor_stackless_tests verification/actor_stackless.cpp)
  target_link_libraries(oresforge_actor_stackless_tests PRIVATE oresforge_scalar_actor)
  target_compile_features(oresforge_actor_stackless_tests PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_stackless_tests PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME oresforge_actor_stackless_host COMMAND oresforge_actor_stackless_tests)
  set_tests_properties(oresforge_actor_stackless_host PROPERTIES TIMEOUT 40)
  # Preserve #101's zero-allocation turn instrumentation on supported linkers.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    foreach(actor_test IN ITEMS
        oresforge_actor_c_arena_tests oresforge_scalar_actor_tests
        oresforge_scalar_heap_safety_tests)
      target_compile_definitions(${actor_test} PRIVATE ORES_ARENA_TEST_ALLOCATIONS=1)
      target_link_options(${actor_test} PRIVATE
        -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free)
    endforeach()
  endif()
  set_tests_properties(oresforge_actor_arena_persistent_scratch
    oresforge_scalar_actor_heap_and_turns oresforge_scalar_heap_safety
    oresforge_actor_heap_frame_bridge_host PROPERTIES TIMEOUT 40)
  set(ORE_NUMERIC_I64_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated_numeric_i64_cases.hpp")
  add_custom_command(
    OUTPUT "${ORE_NUMERIC_I64_HEADER}"
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/generate_numeric_i64_cases.py"
      --corpus "${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1/numeric-parity/source-i64-cases.json"
      --output "${ORE_NUMERIC_I64_HEADER}"
    DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/generate_numeric_i64_cases.py"
      "${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1/numeric-parity/source-i64-cases.json"
    VERBATIM)
  add_custom_target(oresforge_numeric_i64_cases DEPENDS "${ORE_NUMERIC_I64_HEADER}")
  set(ORE_NUMERIC_OVERFLOW_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated_numeric_overflow_cases.hpp")
  add_custom_command(
    OUTPUT "${ORE_NUMERIC_OVERFLOW_HEADER}"
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/generate_numeric_overflow_cases.py"
      --corpus "${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1/numeric-parity/source-i64-overflow-cases.json"
      --output "${ORE_NUMERIC_OVERFLOW_HEADER}"
    DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/generate_numeric_overflow_cases.py"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/generate_numeric_i64_cases.py"
      "${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1/numeric-parity/source-i64-overflow-cases.json"
    VERBATIM)
  add_custom_target(oresforge_numeric_overflow_cases DEPENDS "${ORE_NUMERIC_OVERFLOW_HEADER}")
  # Host compiler source-byte admission test: no guest-language execution
  # or Python tooling is required.
  add_executable(oresforge_source_utf8_offsets
    verification/source_utf8_offsets_test.cpp)
  target_include_directories(oresforge_source_utf8_offsets PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_source_utf8_offsets PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_source_utf8_offsets PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_source_utf8_offsets COMMAND oresforge_source_utf8_offsets)
  set_tests_properties(oresforge_source_utf8_offsets PROPERTIES TIMEOUT 15)
  # Host-policy substrate only; guest syscall interception remains unimplemented.
  add_executable(oresforge_scoped_policy_tests
    contracts/v1/scoped_permission_policy_test.cpp)
  target_include_directories(oresforge_scoped_policy_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1")
  target_compile_features(oresforge_scoped_policy_tests PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_scoped_policy_tests PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME scoped_permission_host_policy_substrate
    COMMAND oresforge_scoped_policy_tests)
  set_tests_properties(scoped_permission_host_policy_substrate PROPERTIES TIMEOUT 15)
  add_executable(oresforge_pinned_tcp_tests
    contracts/v1/scoped_tcp_boundary_test.cpp)
  target_include_directories(oresforge_pinned_tcp_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1")
  target_compile_features(oresforge_pinned_tcp_tests PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_pinned_tcp_tests PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME native_pinned_tcp_host_boundary COMMAND oresforge_pinned_tcp_tests)
  set_tests_properties(native_pinned_tcp_host_boundary PROPERTIES TIMEOUT 15)

  configure_file("${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1/annotation-admission-v1.tsv"
    "${CMAKE_CURRENT_BINARY_DIR}/annotation-admission-v1.tsv" COPYONLY)
  # Keep real source frontend fixtures in CTest's build working directory.
  # These are identical Atto Git blobs to the Java/LLVM/Wasm/.NET contract.
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/http-actor-v1")
  foreach(atto_http_fixture serial-1x1.atto explicit-1x1.atto unsupported-3x4.atto)
    configure_file(
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixtures/http-actor-v1/${atto_http_fixture}"
      "${CMAKE_CURRENT_BINARY_DIR}/http-actor-v1/${atto_http_fixture}"
      COPYONLY)
  endforeach()
  # Real Forge C++ parser and native-call frontend guard. Until verified
  # std library graph linking exists, imports MUST fail, never fake guest PASS.
  add_executable(oresforge_std_import_denial
    verification/atto_std_pure_policy_import_denial.cpp)
  target_link_libraries(oresforge_std_import_denial PRIVATE oresforge_core)
  target_compile_features(oresforge_std_import_denial PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_std_import_denial PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_std_import_denial
    COMMAND oresforge_std_import_denial)
  set_tests_properties(oresforge_std_import_denial PROPERTIES TIMEOUT 15)
  add_executable(oresforge_tests verification/tests.cpp)
  add_dependencies(oresforge_tests oresforge_numeric_i64_cases oresforge_numeric_overflow_cases)
  target_include_directories(oresforge_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
  target_link_libraries(oresforge_tests PRIVATE oresforge_core)
  add_test(NAME oresforge_unit COMMAND oresforge_tests)
  # Exact-formal named scalar value calls; actual source remains evaluation order.
  # Source compiler + IR + interpreter (native code emission is checked by
  # oresforge_native_asm_executable on Linux x86-64/AArch64).
  add_test(NAME oresforge_named_value_call_guest_42
    COMMAND oresforge run
      "${CMAKE_CURRENT_SOURCE_DIR}/contracts/atto-scalar-v1/positive/named-value-reordered.atto")
  set_tests_properties(oresforge_named_value_call_guest_42 PROPERTIES
    PASS_REGULAR_EXPRESSION "^42\n?$" TIMEOUT 10)
  # Host-only reduction quantum; untrusted guest backedges remain fail-closed.
  add_executable(oresforge_amortized_cooperation
    verification/amortized_cooperation_gate_test.cpp)
  target_include_directories(oresforge_amortized_cooperation PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_amortized_cooperation PRIVATE cxx_std_20)
  add_test(NAME oresforge_amortized_cooperation_128
    COMMAND oresforge_amortized_cooperation)
  set_tests_properties(oresforge_amortized_cooperation_128 PROPERTIES TIMEOUT 15)
  add_executable(oresforge_uninstrumented_guest_rejection
    verification/uninstrumented_untrusted_source_reject_test.cpp)
  target_link_libraries(oresforge_uninstrumented_guest_rejection PRIVATE oresforge_core)
  add_test(NAME oresforge_uninstrumented_guest_rejection
    COMMAND oresforge_uninstrumented_guest_rejection)
  set_tests_properties(oresforge_uninstrumented_guest_rejection PROPERTIES TIMEOUT 15)
  # Execute the real stage-0 parser/IR rejection and positive-control checks.
  add_executable(oresforge_match_tilde_failclosed
    verification/atto_match_tilde_failclosed.cpp)
  target_link_libraries(oresforge_match_tilde_failclosed PRIVATE oresforge_core)
  add_test(NAME oresforge_match_tilde_failclosed
    COMMAND oresforge_match_tilde_failclosed)
  # This invokes the real Forge frontend on operator-positive and
  # operator-negative sources, including unreachable declarations.
  add_executable(oresforge_legacy_operator_grammar
    verification/legacy_operator_grammar.cpp)
  target_link_libraries(oresforge_legacy_operator_grammar PRIVATE oresforge_core)
  add_test(NAME oresforge_legacy_operator_grammar
    COMMAND oresforge_legacy_operator_grammar)
  set_tests_properties(oresforge_legacy_operator_grammar PROPERTIES TIMEOUT 15)
  add_executable(oresforge_quoted_template_grammar verification/quoted_template_grammar.cpp)
  target_link_libraries(oresforge_quoted_template_grammar PRIVATE oresforge_core)
  add_test(NAME oresforge_quoted_template_grammar COMMAND oresforge_quoted_template_grammar)
  set_tests_properties(oresforge_quoted_template_grammar PROPERTIES TIMEOUT 15)
  add_executable(oresforge_raw_fence_v1 verification/raw_fence_v1.cpp)
  target_include_directories(oresforge_raw_fence_v1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME oresforge_raw_fence_v1 COMMAND oresforge_raw_fence_v1)
  set_tests_properties(oresforge_raw_fence_v1 PROPERTIES TIMEOUT 30)
  add_executable(oresforge_struct_values tests/struct_values.cpp)
  target_link_libraries(oresforge_struct_values PRIVATE oresforge_core)
  add_test(NAME oresforge_struct_values COMMAND oresforge_struct_values)
  set_tests_properties(oresforge_struct_values PROPERTIES TIMEOUT 15)
  add_executable(oresforge_typed_serde_admission verification/typed_serde_admission.cpp)
  target_link_libraries(oresforge_typed_serde_admission PRIVATE oresforge_core)
  add_test(NAME oresforge_typed_serde_admission COMMAND oresforge_typed_serde_admission)
  set_tests_properties(oresforge_typed_serde_admission PROPERTIES TIMEOUT 15)
  add_test(NAME unsafe_source_fail_closed
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/unsafe_admission.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(unsafe_source_fail_closed PROPERTIES TIMEOUT 100)
  add_test(NAME unsafe_admission_oracle_mutations
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/unsafe_admission_harness_selftest.py")
  set_tests_properties(unsafe_admission_oracle_mutations PROPERTIES TIMEOUT 15)
  add_test(NAME oresforge_annotation_admission
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/annotation_admission.py"
      --compiler "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_annotation_admission PROPERTIES TIMEOUT 90)
  add_test(NAME oresforge_with_admission
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/with_admission.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_with_admission PROPERTIES TIMEOUT 90)
  add_executable(oresforge_logical_word_admission verification/logical_word_admission.cpp)
  target_link_libraries(oresforge_logical_word_admission PRIVATE oresforge_core)
  add_test(NAME oresforge_logical_word_admission COMMAND oresforge_logical_word_admission)
  set_tests_properties(oresforge_logical_word_admission PROPERTIES TIMEOUT 20)
  add_test(NAME oresforge_logical_word_cli_no_publication
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/logical_word_cli_no_publication.py"
      "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_logical_word_cli_no_publication PROPERTIES TIMEOUT 60)
  add_test(NAME oresforge_logical_word_cli_no_publication_optimized
    COMMAND "${Python3_EXECUTABLE}" -O
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/logical_word_cli_no_publication.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_logical_word_cli_no_publication_optimized PROPERTIES TIMEOUT 60)
  # Unicode source-preflight regression, including visible parser admission.
  add_executable(oresforge_source_unicode_control verification/source_unicode_control_test.cpp)
  target_link_libraries(oresforge_source_unicode_control PRIVATE oresforge_core)
  add_test(NAME oresforge_source_unicode_control COMMAND oresforge_source_unicode_control)
  set_tests_properties(oresforge_source_unicode_control PROPERTIES TIMEOUT 15)
  # Stage-0 single-file AttoLang path admission. Imports remain fail-closed in Forge.
  add_test(NAME oresforge_cli_atto_guest
    COMMAND oresforge run "${CMAKE_CURRENT_SOURCE_DIR}/examples/hello.atto")
  set_tests_properties(oresforge_cli_atto_guest PROPERTIES
    PASS_REGULAR_EXPRESSION "^14\n?$" TIMEOUT 10)
  # Real compiler check mode: no program result is published on success,
  # and parser, unsupported semantics, and checked-i64 failures stay closed.
  add_test(NAME oresforge_cli_scalar_check
    COMMAND "${CMAKE_COMMAND}"
      "-DCOMPILER=$<TARGET_FILE:oresforge>"
      "-DVALID=${CMAKE_CURRENT_SOURCE_DIR}/examples/hello.atto"
      "-DOVERFLOW=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scalar-check/overflow.atto"
      "-DUNSUPPORTED=${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/scalar-check/unsupported.atto"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/verification/scalar_check_cli.cmake")
  set_tests_properties(oresforge_cli_scalar_check PROPERTIES TIMEOUT 45)
  # Exact shared scalar source; execute emitted native code, not a host model.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
    add_test(NAME oresforge_shared_atto_native_scalar_aot
      COMMAND "${CMAKE_COMMAND}"
        "-DFORGE_COMPILER=$<TARGET_FILE:oresforge>"
        "-DFORGE_CXX=${CMAKE_CXX_COMPILER}"
        "-DPOSITIVE=${CMAKE_CURRENT_SOURCE_DIR}/contracts/atto-parity-v1/add.atto"
        "-DNEGATIVE=${CMAKE_CURRENT_SOURCE_DIR}/contracts/atto-parity-v1/reject-unknown.atto"
        "-DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/atto-shared-scalar-native"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/verification/atto_scalar_native.cmake")
    set_tests_properties(oresforge_shared_atto_native_scalar_aot PROPERTIES TIMEOUT 90)
    add_test(NAME oresforge_declarative_export_native
      COMMAND "${CMAKE_COMMAND}"
        "-DFORGE_COMPILER=$<TARGET_FILE:oresforge>"
        "-DFORGE_CXX=${CMAKE_CXX_COMPILER}"
        "-DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/atto-export-native"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/verification/declarative_export_native.cmake")
    set_tests_properties(oresforge_declarative_export_native PROPERTIES TIMEOUT 90)
  endif()
  add_test(NAME oresforge_cli_legacy_ores_guest
    COMMAND oresforge run "${CMAKE_CURRENT_SOURCE_DIR}/examples/hello.ores")
  set_tests_properties(oresforge_cli_legacy_ores_guest PROPERTIES
    PASS_REGULAR_EXPRESSION "^14\n?$" TIMEOUT 10)
  add_executable(oresforge_generator_frame_v1 verification/generator_frame_v1_test.cpp)
  target_link_libraries(oresforge_generator_frame_v1 PRIVATE oresforge_core)
  target_compile_features(oresforge_generator_frame_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_generator_frame_v1 PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_generator_frame_v1 COMMAND oresforge_generator_frame_v1)
  set_tests_properties(oresforge_generator_frame_v1 PROPERTIES TIMEOUT 20)
  add_executable(oresforge_state_region_provenance
    verification/state_region_provenance.cpp)
  target_include_directories(oresforge_state_region_provenance PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_state_region_provenance PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_state_region_provenance PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_state_region_provenance_v1
    COMMAND oresforge_state_region_provenance)
  set_tests_properties(oresforge_state_region_provenance_v1 PROPERTIES TIMEOUT 15)
  add_executable(oresforge_state_region_ledger verification/state_region_ledger_test.cpp)
  target_include_directories(oresforge_state_region_ledger PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_state_region_ledger PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_state_region_ledger PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_state_region_ledger_v1 COMMAND oresforge_state_region_ledger)
  set_tests_properties(oresforge_state_region_ledger_v1 PROPERTIES TIMEOUT 15)
  add_executable(oresforge_protected_scalar_state verification/protected_scalar_state_test.cpp)
  target_include_directories(oresforge_protected_scalar_state PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_protected_scalar_state PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_protected_scalar_state PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_protected_scalar_state_v1 COMMAND oresforge_protected_scalar_state)
  set_tests_properties(oresforge_protected_scalar_state_v1 PROPERTIES TIMEOUT 15)
  # Host-only positive filesystem resolution substrate, not guest import linking.
  add_executable(oresforge_root_resolver_test verification/project_root_resolver_test.cpp)
  target_include_directories(oresforge_root_resolver_test PRIVATE .)
  target_compile_features(oresforge_root_resolver_test PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_root_resolver_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_project_root_resolver_host_only COMMAND oresforge_root_resolver_test)
  set_tests_properties(oresforge_project_root_resolver_host_only PROPERTIES TIMEOUT 20)
  # Already present in main via PR #34; keep these registrations exactly once.
  # This is a trusted-local mailbox policy regression, not a process sandbox
  # or compiled Oreslang tenant execution test.
  add_executable(oresforge_tenant_isolation_policy verification/tenant_isolation_policy.cpp)
  target_link_libraries(oresforge_tenant_isolation_policy PRIVATE oresforge_core)
  add_test(NAME oresforge_tenant_isolation_policy COMMAND oresforge_tenant_isolation_policy)
  set_tests_properties(oresforge_tenant_isolation_policy PROPERTIES TIMEOUT 15)
  add_executable(oresforge_mailbox_destructor verification/actor_mailbox_destructor.cpp)
  target_link_libraries(oresforge_mailbox_destructor PRIVATE oresforge_core)
  add_test(NAME oresforge_actor_mailbox_destructor COMMAND oresforge_mailbox_destructor)
  add_executable(oresforge_mailbox_limits verification/actor_mailbox_limits.cpp)
  target_link_libraries(oresforge_mailbox_limits PRIVATE oresforge_core)
  add_test(NAME oresforge_actor_mailbox_limits COMMAND oresforge_mailbox_limits)
  add_executable(oresforge_mailbox_auth_precedence verification/actor_mailbox_authority_precedence.cpp)
  target_link_libraries(oresforge_mailbox_auth_precedence PRIVATE oresforge_core)
  add_test(NAME oresforge_actor_mailbox_auth_precedence COMMAND oresforge_mailbox_auth_precedence)
  # Exercise the real mailbox with concurrent sends, deep-copy ownership,
  # backpressure, byte-credit recovery and generation/authority fencing.
  find_package(Threads REQUIRED)
  add_executable(oresforge_mailbox_stress verification/actor_mailbox_concurrency.cpp)
  target_link_libraries(oresforge_mailbox_stress PRIVATE oresforge_core Threads::Threads)
  add_test(NAME oresforge_actor_mailbox_concurrency COMMAND oresforge_mailbox_stress)
  set_tests_properties(oresforge_actor_mailbox_concurrency PROPERTIES TIMEOUT 60)
  add_executable(oresforge_mailbox_mpmc verification/actor_mailbox_mpmc.cpp)
  target_link_libraries(oresforge_mailbox_mpmc PRIVATE oresforge_core Threads::Threads)
  add_test(NAME oresforge_actor_mailbox_mpmc COMMAND oresforge_mailbox_mpmc)
  set_tests_properties(oresforge_actor_mailbox_mpmc PROPERTIES TIMEOUT 60)
  set_tests_properties(oresforge_actor_mailbox_limits PROPERTIES TIMEOUT 20)
  # Independent native heap and logical frame stack per authenticated
  # mailbox incarnation. This is real C++ host execution, not .atto lowering.
  add_executable(oresforge_actor_incarnation_memory_v1
    verification/actor_incarnation_memory_v1_test.cpp)
  target_link_libraries(oresforge_actor_incarnation_memory_v1
    PRIVATE oresforge_core Threads::Threads)
  target_compile_features(oresforge_actor_incarnation_memory_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_incarnation_memory_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_actor_incarnation_memory_v1_host
    COMMAND oresforge_actor_incarnation_memory_v1)
  set_tests_properties(oresforge_actor_incarnation_memory_v1_host
    PROPERTIES TIMEOUT 30)
  # One trusted owner binds mailbox generation, the physical actor turn and
  # separate native heap/frame memory. This is a host-only lifecycle check.
  add_executable(oresforge_actor_incarnation_owner_v1
    verification/actor_incarnation_owner_v1_test.cpp)
  target_link_libraries(oresforge_actor_incarnation_owner_v1
    PRIVATE oresforge_core Threads::Threads)
  target_compile_features(oresforge_actor_incarnation_owner_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_incarnation_owner_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_actor_incarnation_owner_v1_host
    COMMAND oresforge_actor_incarnation_owner_v1)
  set_tests_properties(oresforge_actor_incarnation_owner_v1_host
    PROPERTIES TIMEOUT 30)
  # Actual ActorIncarnationOwnerV1 native DATA/STOP fence parity, host only.
  add_executable(oresforge_supervisor_data_fence_parity_v1
    verification/supervisor_data_fence_parity_v1_test.cpp)
  target_link_libraries(oresforge_supervisor_data_fence_parity_v1
    PRIVATE oresforge_core Threads::Threads)
  target_compile_features(oresforge_supervisor_data_fence_parity_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_supervisor_data_fence_parity_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME oresforge_supervisor_data_fence_parity_v1_host
    COMMAND oresforge_supervisor_data_fence_parity_v1)
  set_tests_properties(oresforge_supervisor_data_fence_parity_v1_host
    PROPERTIES TIMEOUT 45)
  # Long-lived native mailbox generation/reuse regression (host only).
  add_executable(oresforge_mailbox_incarnation_reuse_v1
    verification/mailbox_incarnation_reuse_v1_test.cpp)
  target_link_libraries(oresforge_mailbox_incarnation_reuse_v1
    PRIVATE oresforge_core Threads::Threads)
  target_compile_features(oresforge_mailbox_incarnation_reuse_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_mailbox_incarnation_reuse_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_mailbox_incarnation_reuse_v1_host
    COMMAND oresforge_mailbox_incarnation_reuse_v1)
  set_tests_properties(oresforge_mailbox_incarnation_reuse_v1_host
    PROPERTIES TIMEOUT 60)
  add_executable(oresforge_monotonic_domain_v1
    verification/monotonic_domain_v1_test.cpp)
  target_link_libraries(oresforge_monotonic_domain_v1 PRIVATE Threads::Threads)
  target_include_directories(oresforge_monotonic_domain_v1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_monotonic_domain_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_monotonic_domain_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_monotonic_domain_v1_host
    COMMAND oresforge_monotonic_domain_v1)
  set_tests_properties(oresforge_monotonic_domain_v1_host PROPERTIES TIMEOUT 30)
  add_executable(oresforge_actor_arena_domain_reuse_v1
    verification/actor_arena_domain_reuse_v1_test.cpp)
  target_link_libraries(oresforge_actor_arena_domain_reuse_v1 PRIVATE Threads::Threads)
  target_include_directories(oresforge_actor_arena_domain_reuse_v1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_actor_arena_domain_reuse_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_arena_domain_reuse_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_actor_arena_domain_reuse_v1_host
    COMMAND oresforge_actor_arena_domain_reuse_v1)
  set_tests_properties(oresforge_actor_arena_domain_reuse_v1_host PROPERTIES TIMEOUT 60)
  # Portable scalar collection differential over actual host-owned slots.
  add_executable(oresforge_collection_inline_actor_arena
    verification/collection_inline_actor_arena_test.cpp)
  target_link_libraries(oresforge_collection_inline_actor_arena PRIVATE Threads::Threads)
  target_include_directories(oresforge_collection_inline_actor_arena PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_collection_inline_actor_arena PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_collection_inline_actor_arena PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_collection_inline_actor_arena_host
    COMMAND oresforge_collection_inline_actor_arena)
  set_tests_properties(oresforge_collection_inline_actor_arena_host PROPERTIES TIMEOUT 60 LABELS "host-only;collection-storage")
  # Independent sustained native host-owner lifecycle regression.
  add_executable(oresforge_actor_owner_lifetime_v1
    verification/actor_owner_lifetime_v1_test.cpp)
  target_link_libraries(oresforge_actor_owner_lifetime_v1
    PRIVATE oresforge_core Threads::Threads)
  target_compile_features(oresforge_actor_owner_lifetime_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_owner_lifetime_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_actor_owner_lifetime_v1_host
    COMMAND oresforge_actor_owner_lifetime_v1)
  # Million-cycle sanitizer run needs more time than the old 100k regression.
  set_tests_properties(oresforge_actor_owner_lifetime_v1_host PROPERTIES TIMEOUT 900)
  add_executable(oresforge_mailbox_model verification/actor_mailbox_model.cpp)
  target_link_libraries(oresforge_mailbox_model PRIVATE oresforge_core)
  add_test(NAME oresforge_actor_mailbox_model COMMAND oresforge_mailbox_model)
  set_tests_properties(oresforge_actor_mailbox_model PROPERTIES TIMEOUT 30)
  # Deterministic test-only allocation faults, linked to the real native mailbox.
  add_executable(oresforge_mailbox_allocation_failure verification/actor_mailbox_allocation_failure.cpp)
  target_link_libraries(oresforge_mailbox_allocation_failure PRIVATE oresforge_core)
  target_compile_features(oresforge_mailbox_allocation_failure PRIVATE cxx_std_20)
  add_test(NAME oresforge_actor_mailbox_allocation_failure COMMAND oresforge_mailbox_allocation_failure)
  set_tests_properties(oresforge_actor_mailbox_allocation_failure PROPERTIES TIMEOUT 20)
  add_executable(oresforge_actor_pipeline_selector verification/actor_pipeline_selector_test.cpp)
  target_include_directories(oresforge_actor_pipeline_selector PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_actor_pipeline_selector PRIVATE cxx_std_20)
  target_link_libraries(oresforge_actor_pipeline_selector PRIVATE oresforge_core Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_pipeline_selector PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME forge_actor_pipeline_selector_host COMMAND oresforge_actor_pipeline_selector)
  set_tests_properties(forge_actor_pipeline_selector_host PROPERTIES TIMEOUT 30)
  foreach(kind policy concurrency)
    add_executable(oresforge_actor_pipeline_${kind} verification/actor_pipeline_${kind}_test.cpp)
    target_include_directories(oresforge_actor_pipeline_${kind} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(oresforge_actor_pipeline_${kind} PRIVATE cxx_std_20)
    target_link_libraries(oresforge_actor_pipeline_${kind} PRIVATE Threads::Threads)
    add_test(NAME forge_actor_pipeline_${kind}_host COMMAND oresforge_actor_pipeline_${kind})
    set_tests_properties(forge_actor_pipeline_${kind}_host PROPERTIES TIMEOUT 30)
  endforeach()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME forge_actor_pipeline_contract_mutations COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1/test_actor_pipeline_v1.py")
  set_tests_properties(forge_actor_pipeline_contract_mutations PROPERTIES TIMEOUT 60)
  add_executable(oresforge_actor_arena_tests verification/actor_arena_test.cpp)
  target_link_libraries(oresforge_actor_arena_tests PRIVATE oresforge_core)
  add_test(NAME oresforge_actor_arena COMMAND oresforge_actor_arena_tests)
  add_executable(oresforge_actor_arena_copy_tests verification/actor_arena_copy_test.cpp)
  target_include_directories(oresforge_actor_arena_copy_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_actor_arena_copy_tests PRIVATE cxx_std_20)
  target_link_libraries(oresforge_actor_arena_copy_tests PRIVATE Threads::Threads)
  add_test(NAME oresforge_actor_arena_staged_copy_host COMMAND oresforge_actor_arena_copy_tests)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME oresforge_cli_source_budget
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/cli_source_budget.py"
      "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_cli_source_budget PROPERTIES TIMEOUT 20)
  # Explicit bootstrap denial of ETS/pg before scalar interpreter/JIT/IR
  # publication. These are compiler negative tests, not guest feature proof.
  add_test(NAME oresforge_ets_pg_fail_closed_source
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/ets_pg_source_admission.py"
      "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_ets_pg_fail_closed_source PROPERTIES TIMEOUT 30)
  # Real compiler reject test: comma :: / typed inline => Type -> lambdas
  # are still unsupported in Forge stage-0; no false parity receipt.
  add_test(NAME oresforge_comma_lambda_fail_closed
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/comma_lambda_source_admission.py"
      "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_comma_lambda_fail_closed PROPERTIES TIMEOUT 90)
  # Source to IR interpreter (not machine code or native AOT parity).
  add_test(NAME oresforge_source_i64_interpreter
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/source_i64_executable.py"
      --compiler "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_source_i64_interpreter PROPERTIES TIMEOUT 100)
endif()
# Static-facts v0: only literal main admitted, with actual Forge verified IR.
if(BUILD_TESTING)
  add_test(NAME oresforge_static_facts_v0_negative
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/static_facts_v0.py" --self-test)
  add_test(NAME oresforge_static_facts_v0_real_compiler
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/static_facts_v0.py"
      --compiler "$<TARGET_FILE:oresforge>"
      --source "${CMAKE_CURRENT_SOURCE_DIR}/contracts/scalar/v1/fixtures/literal-42.ores")
  set_tests_properties(oresforge_static_facts_v0_negative oresforge_static_facts_v0_real_compiler
    PROPERTIES TIMEOUT 30)
endif()
if(ORESFORGE_FUZZ)
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "libFuzzer requires Clang")
  endif()
  # Instrument the actual compiler implementation, not only the harness.
  # -fsanitize=fuzzer-no-link keeps the static library linkable with libFuzzer.
  target_compile_options(oresforge_core PRIVATE
    -fsanitize=fuzzer-no-link,address,undefined -fno-omit-frame-pointer)
  add_executable(oresforge_fuzz verification/fuzz_frontend.cpp)
  target_link_libraries(oresforge_fuzz PRIVATE oresforge_core)
  target_compile_options(oresforge_fuzz PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_options(oresforge_fuzz PRIVATE -fsanitize=fuzzer,address,undefined)
  # Stateful differential fuzzing against the actual actor mailbox implementation.
  add_executable(oresforge_mailbox_fuzz verification/fuzz_actor_mailbox.cpp)
  target_link_libraries(oresforge_mailbox_fuzz PRIVATE oresforge_core)
  target_compile_options(oresforge_mailbox_fuzz PRIVATE -fsanitize=fuzzer,address,undefined)
  target_link_options(oresforge_mailbox_fuzz PRIVATE -fsanitize=fuzzer,address,undefined)
endif()

# Admission gates for language surfaces that this backend does not lower yet.
if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME value_boundary_admission
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/value_boundaries.py"
      "$<TARGET_FILE:oresforge>")
  set_tests_properties(value_boundary_admission PROPERTIES TIMEOUT 90)
  add_test(NAME forge_channel_ownership_all_modes COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/channel_ownership_all_modes.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_channel_ownership_all_modes PROPERTIES TIMEOUT 90)
  add_test(NAME forge_ifnot_unless_lane_admission COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/ifnot_unless_lane_admission.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_ifnot_unless_lane_admission PROPERTIES TIMEOUT 60)
  add_test(NAME forge_trap_sum_scalar_lane COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/trap_sum_scalar_lane.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_trap_sum_scalar_lane PROPERTIES TIMEOUT 60)
  add_test(NAME forge_atto_semantic_negative_gate COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/atto_semantic_negative_gate.py" --compiler "$<TARGET_FILE:oresforge>")
  add_test(NAME forge_atto_semantic_negative_oracle COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/atto_semantic_negative_gate.py" --self-test)
  set_tests_properties(forge_atto_semantic_negative_gate forge_atto_semantic_negative_oracle PROPERTIES TIMEOUT 60)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
    add_test(NAME forge_dispatch_corpus_integrity COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/verify-dispatch-corpus-v1.sh")
    add_test(NAME forge_dispatch_native_v1 COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/scripts/test-dispatch-native-v1.sh")
    # Pin the checkout at configure time; tests independently reject drift.
    execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" OUTPUT_VARIABLE FORGE_DISPATCH_HEAD OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE FORGE_DISPATCH_GIT)
    if(FORGE_DISPATCH_GIT EQUAL 0)
      set_tests_properties(forge_dispatch_corpus_integrity forge_dispatch_native_v1 PROPERTIES ENVIRONMENT "EXPECTED_HEAD=${FORGE_DISPATCH_HEAD};ORESFORGE=$<TARGET_FILE:oresforge>" TIMEOUT 60)
    else()
      set_tests_properties(forge_dispatch_corpus_integrity forge_dispatch_native_v1 PROPERTIES DISABLED TRUE)
    endif()
  endif()
  add_test(NAME forge_structural_v2_integrity COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-structural-v2.py" --check)
  add_test(NAME forge_structural_v2_mutations COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-structural-v2.py" --self-test)
  add_test(NAME forge_structural_v2_abi_admission COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/structural_v2_abi_admission.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_structural_v2_integrity forge_structural_v2_mutations forge_structural_v2_abi_admission PROPERTIES TIMEOUT 60)
  add_test(NAME forge_execution_domain_all_modes_admission
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/execution_domain_all_modes.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_execution_domain_all_modes_admission PROPERTIES TIMEOUT 90)
  # Source admission only: reject unsupported Option/Result/reactive guest forms.
  add_test(NAME elm_composition_source_admission
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/elm_composition_admission.py"
      "$<TARGET_FILE:oresforge>")
  set_tests_properties(elm_composition_source_admission PROPERTIES TIMEOUT 90)
  add_test(NAME numeric_reference_and_capability_admission
    COMMAND "${Python3_EXECUTABLE}" -m unittest discover
      -s "${CMAKE_CURRENT_SOURCE_DIR}/tests" -p "test_numeric_*.py" -v)
  set_tests_properties(numeric_reference_and_capability_admission PROPERTIES TIMEOUT 30)
  add_test(NAME refinement_admission
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/refinement_admission_gate.py"
      --compiler "$<TARGET_FILE:oresforge>")
  set_tests_properties(refinement_admission PROPERTIES TIMEOUT 60)
  # Shared Java-reference scalar source fixtures: executed guest values + negative admission.
  add_test(NAME source_scalar_parity
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/contracts/scalar/v1/run.py"
      --backend forge --mode stdout-i64 --command "$<TARGET_FILE:oresforge> run {source}")
  set_tests_properties(source_scalar_parity PROPERTIES TIMEOUT 240)
  # Bootstrap Forge must reject all source imports until a verified module
  # graph exists; no successful scalar IR may be published from such source.
  add_test(NAME source_import_parity_admission
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/import_parity_admission.py"
      "$<TARGET_FILE:oresforge>")
  set_tests_properties(source_import_parity_admission PROPERTIES TIMEOUT 60)
  # Real frontend must NOT publish partial actor IR or assembly until
  # actor heap/frame lowering is connected to compiled .atto source.
  add_test(NAME forge_actor_source_admission_fail_closed
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/actor_frames_source_admission.py"
      "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_actor_source_admission_fail_closed PROPERTIES TIMEOUT 120)
  add_test(NAME scalar_parity_harness_selftest
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/contracts/scalar/v1/selftest.py")
  set_tests_properties(scalar_parity_harness_selftest PROPERTIES TIMEOUT 30)

endif()

# A real host assembler/linker executes the emitted entry and compares its
# printed i64 value with the checked source interpreter. This is a *stage-0*
# native smoke only: it does not execute an Oreslang-written compiler.
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|aarch64|arm64)$")
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME oresforge_native_asm_executable
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_asm_executable.py"
      --compiler "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_native_asm_executable PROPERTIES TIMEOUT 180)
  add_test(NAME oresforge_runtime_argument_native_executable
    COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/verification/runtime_native_executable.py"
      --compiler "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_runtime_argument_native_executable PROPERTIES TIMEOUT 180)
  # New opt-in callable language: real x86-64 interfunction calls, lazy if,
  # direct/mutual recursion and bounded native stack-depth traps.
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
    add_test(NAME forge_bounded_actor_native_leaf
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/actor_native_leaf.py"
        "$<TARGET_FILE:oresforge>" "${CMAKE_CXX_COMPILER}")
    set_tests_properties(forge_bounded_actor_native_leaf PROPERTIES TIMEOUT 120)
    add_test(NAME forge_bounded_actor_native_blocks
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/actor_native_blocks.py"
        "$<TARGET_FILE:oresforge>" "${CMAKE_CXX_COMPILER}")
    set_tests_properties(forge_bounded_actor_native_blocks PROPERTIES TIMEOUT 180)
    add_test(NAME forge_actor_native_conditional
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/actor_native_conditional.py"
        "$<TARGET_FILE:oresforge>" "${CMAKE_CXX_COMPILER}")
    set_tests_properties(forge_actor_native_conditional PROPERTIES TIMEOUT 120)
    add_test(NAME oresforge_real_native_recursive_calls
      COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_call_executable.py"
        --compiler "$<TARGET_FILE:oresforge>")
    set_tests_properties(oresforge_real_native_recursive_calls PROPERTIES TIMEOUT 180)
    add_test(NAME forge_native_checked_reassociation
      COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_checked_reassociation.py"
        --compiler "$<TARGET_FILE:oresforge>")
    set_tests_properties(forge_native_checked_reassociation PROPERTIES TIMEOUT 180 LABELS "native;checked-arithmetic")
    add_test(NAME forge_native_checked_distributivity
      COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_checked_distributivity.py"
        --compiler "$<TARGET_FILE:oresforge>")
    set_tests_properties(forge_native_checked_distributivity PROPERTIES TIMEOUT 240 LABELS "native;checked-arithmetic")
    add_test(NAME forge_native_checked_cancellation
      COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_checked_cancellation.py"
        --compiler "$<TARGET_FILE:oresforge>")
    set_tests_properties(forge_native_checked_cancellation PROPERTIES TIMEOUT 180 LABELS "native;checked-arithmetic")
    add_test(NAME forge_index_linked_native_invariance
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/index_linked_native_invariance.py"
        "$<TARGET_FILE:oresforge>" "${CMAKE_CXX_COMPILER}")
    set_tests_properties(forge_index_linked_native_invariance PROPERTIES TIMEOUT 120 LABELS "native;index")
    add_test(NAME oresforge_native_stack_floor_v1
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_stack_floor_v1.py"
        --compiler "$<TARGET_FILE:oresforge>")
    set_tests_properties(oresforge_native_stack_floor_v1 PROPERTIES TIMEOUT 120 LABELS "native;stack;experimental")
    add_test(NAME oresforge_native_canonical_remainder
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_call_remainder.py"
        "$<TARGET_FILE:oresforge>")
    set_tests_properties(oresforge_native_canonical_remainder PROPERTIES TIMEOUT 180 LABELS "native;arithmetic;parity")
    add_test(NAME oresforge_native_scalar_abi_allocation
      COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_scalar_abi_allocation.py"
        --compiler "$<TARGET_FILE:oresforge>")
    set_tests_properties(oresforge_native_scalar_abi_allocation PROPERTIES TIMEOUT 180 LABELS "native;allocation;abi")
    # Unsupported counted select must fail through every real CLI mode.
    add_test(NAME oresforge_mixed_counted_select_admission
      COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/verification/mixed_counted_select_admission.py"
        "$<TARGET_FILE:oresforge>")
    set_tests_properties(oresforge_mixed_counted_select_admission PROPERTIES TIMEOUT 180)
    add_test(NAME oresforge_protected_state_intrinsic_denial
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/state-intrinsic-denial.sh"
        "$<TARGET_FILE:oresforge>")
    set_tests_properties(oresforge_protected_state_intrinsic_denial PROPERTIES
      WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" TIMEOUT 90)
    # The pinned core library is executable through the typed callable lane.
    # Keep it in the full GCC/Clang/sanitizer matrix, not just a path-filtered workflow.
    add_test(NAME oresforge_core_types_native
      COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/verification/core_types_native.py"
        --compiler "$<TARGET_FILE:oresforge>")
    set_tests_properties(oresforge_core_types_native PROPERTIES TIMEOUT 180)
  endif()
endif()

# HOST-ONLY AI dispatch fencing parity v1; NOT an Oreslang guest / durable store.
if(BUILD_TESTING)
  add_executable(ores_agent_host_dispatch_parity_v1
    contracts/v1/agent-dispatch/agent_host_dispatch_test.cpp)
  target_include_directories(ores_agent_host_dispatch_parity_v1 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/contracts/v1/agent-dispatch")
  target_compile_features(ores_agent_host_dispatch_parity_v1 PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(ores_agent_host_dispatch_parity_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME agent_model_dispatch_host_fencing_v1
    COMMAND ores_agent_host_dispatch_parity_v1)
  set_tests_properties(agent_model_dispatch_host_fencing_v1 PROPERTIES TIMEOUT 15)
endif()

# Host-only tenant isolate admission. Executable native guest sandboxing is NOT proven.
if(BUILD_TESTING)
  add_executable(oresforge_isolate_host_test verification/isolate_host_test.cpp)
  target_include_directories(oresforge_isolate_host_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_isolate_host_test PRIVATE cxx_std_20)
  find_package(Threads REQUIRED)
  target_link_libraries(oresforge_isolate_host_test PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_isolate_host_test PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME oresforge_tenant_isolate_host_admission COMMAND oresforge_isolate_host_test)
  set_tests_properties(oresforge_tenant_isolate_host_admission PROPERTIES TIMEOUT 30)
endif()

# First verified native Forge IsolateVM bridge: compile .ores to actual
# runtime-argument x86-64 assembly, link with an independent C++ host driver,
# run two tenant states against the same guest machine code.
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
  add_test(NAME oresforge_compiled_tenant_isolate_native
    COMMAND "${CMAKE_COMMAND}"
      "-DORESFORGE_COMPILER=$<TARGET_FILE:oresforge>"
      "-DORESFORGE_CXX=${CMAKE_CXX_COMPILER}"
      "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
      "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/tenant_native_entry"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/verification/tenant_native_entry.cmake")
  set_tests_properties(oresforge_compiled_tenant_isolate_native PROPERTIES TIMEOUT 90)
endif()

# HOST-ONLY Option<T> recursive flatten substrate. Source-language admission,
# Future<T> scheduler integration, and guest execution remain independent gates.
if(BUILD_TESTING)
  add_executable(oresforge_wrapper_flatten_option_host verification/wrapper_flatten_option_host_test.cpp)
  target_include_directories(oresforge_wrapper_flatten_option_host PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/runtime")
  # std::optional: do not rely on the compiler default standard (AppleClang < C++17).
  target_compile_features(oresforge_wrapper_flatten_option_host PRIVATE cxx_std_17)
  target_compile_options(oresforge_wrapper_flatten_option_host PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Werror>)
  add_test(NAME forge_wrapper_option_host_conformance COMMAND oresforge_wrapper_flatten_option_host)
  set_tests_properties(forge_wrapper_option_host_conformance PROPERTIES TIMEOUT 20)
endif()

# Actor-owned logical byte frames, host runtime foundation only.
if(BUILD_TESTING)
  find_package(Threads REQUIRED)
  add_executable(oresforge_actor_frames_tests verification/actor_frames.cpp)
  target_include_directories(oresforge_actor_frames_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_actor_frames_tests PRIVATE cxx_std_20)
  target_link_libraries(oresforge_actor_frames_tests PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_frames_tests PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME oresforge_actor_private_frames_host COMMAND oresforge_actor_frames_tests)

  add_executable(oresforge_select_continuation_lease_host verification/select_continuation_lease_host.cpp)
  target_include_directories(oresforge_select_continuation_lease_host PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_select_continuation_lease_host PRIVATE cxx_std_20)
  target_link_libraries(oresforge_select_continuation_lease_host PRIVATE Threads::Threads)
  add_test(NAME oresforge_select_continuation_lease_host COMMAND oresforge_select_continuation_lease_host)

  # Exact shared LLVM regression: independent concurrent owner settlement.
  add_executable(oresforge_select_continuation_multi_owner_host
    verification/native_select_continuation_multi_owner_test.cpp)
  target_include_directories(oresforge_select_continuation_multi_owner_host PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(oresforge_select_continuation_multi_owner_host PRIVATE cxx_std_20)
  target_compile_options(oresforge_select_continuation_multi_owner_host PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Werror>)
  target_link_libraries(oresforge_select_continuation_multi_owner_host PRIVATE Threads::Threads)
  add_test(NAME oresforge_select_continuation_multi_owner_host
    COMMAND oresforge_select_continuation_multi_owner_host)
  set_tests_properties(oresforge_select_continuation_multi_owner_host PROPERTIES TIMEOUT 60)

  # Ordinary C++ allocation probe; separate executable isolates replacement new.
  add_executable(oresforge_select_continuation_allocations_host
    verification/native_select_continuation_allocation_test.cpp)
  target_include_directories(oresforge_select_continuation_allocations_host PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(oresforge_select_continuation_allocations_host PRIVATE cxx_std_20)
  target_compile_options(oresforge_select_continuation_allocations_host PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Werror>)
  target_link_libraries(oresforge_select_continuation_allocations_host PRIVATE Threads::Threads)
  add_test(NAME oresforge_select_continuation_allocations_host
    COMMAND oresforge_select_continuation_allocations_host)
  set_tests_properties(oresforge_select_continuation_allocations_host PROPERTIES
    TIMEOUT 60 LABELS "host-only;continuation;allocation")

  add_executable(oresforge_continuation_heap_retirement_host
    verification/native_continuation_heap_retirement_test.cpp)
  target_include_directories(oresforge_continuation_heap_retirement_host PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/shared" "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_continuation_heap_retirement_host PRIVATE cxx_std_20)
  target_compile_definitions(oresforge_continuation_heap_retirement_host PRIVATE ATTO_FORGE_HEAP=1)
  target_link_libraries(oresforge_continuation_heap_retirement_host PRIVATE Threads::Threads)
  add_test(NAME oresforge_continuation_heap_retirement_host COMMAND oresforge_continuation_heap_retirement_host)
  set_tests_properties(oresforge_continuation_heap_retirement_host PROPERTIES TIMEOUT 60 LABELS "host-only;continuation;heap-retirement")

  set_tests_properties(oresforge_actor_private_frames_host PROPERTIES
    TIMEOUT 30 LABELS "host-only;actor-logical-frames")

  # A separate executable keeps the allocation instrumentation local to the probe.
  add_executable(oresforge_actor_frame_allocations verification/actor_frames_allocations.cpp)
  target_include_directories(oresforge_actor_frame_allocations PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_actor_frame_allocations PRIVATE cxx_std_20)
  target_link_libraries(oresforge_actor_frame_allocations PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_frame_allocations PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME oresforge_actor_frames_ordinary_allocations_host COMMAND oresforge_actor_frame_allocations)
  set_tests_properties(oresforge_actor_frames_ordinary_allocations_host PROPERTIES
    TIMEOUT 30 LABELS "host-only;actor-logical-frames;allocation")

  # Host typed scalar frame interpreter; never a compiled guest receipt.
  foreach(vm_test IN ITEMS actor_frame_vm_host actor_frame_vm_quota)
    add_executable(oresforge_${vm_test} verification/${vm_test}.cpp)
    target_include_directories(oresforge_${vm_test} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(oresforge_${vm_test} PRIVATE cxx_std_20)
    target_link_libraries(oresforge_${vm_test} PRIVATE Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(oresforge_${vm_test} PRIVATE
        -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
    endif()
    add_test(NAME oresforge_${vm_test} COMMAND oresforge_${vm_test})
    set_tests_properties(oresforge_${vm_test} PROPERTIES TIMEOUT 30 LABELS "host-only;actor-logical-frames")
  endforeach()


endif()

# Linux x86-64 native actor stack/heap substrate. HOST CALLBACKS ONLY:
# this is not `define actor` guest compilation or a tenant sandbox.
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64)$")
  add_executable(oresforge_actor_stack_domain
    verification/actor_stack_domain_test.cpp)
  target_include_directories(oresforge_actor_stack_domain PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_actor_stack_domain PRIVATE cxx_std_20)
  find_package(Threads REQUIRED)
  target_link_libraries(oresforge_actor_stack_domain PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_stack_domain PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME forge_actor_stack_domain_host_v1 COMMAND oresforge_actor_stack_domain)
  set_tests_properties(forge_actor_stack_domain_host_v1 PROPERTIES
    TIMEOUT 30 LABELS "host-only;native-actor-stack")
  add_executable(oresforge_cooperative_actor_scheduler verification/actor_cooperative_scheduler_test.cpp)
  target_include_directories(oresforge_cooperative_actor_scheduler PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_cooperative_actor_scheduler PRIVATE cxx_std_20)
  target_link_libraries(oresforge_cooperative_actor_scheduler PRIVATE oresforge_core Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_cooperative_actor_scheduler PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME forge_cooperative_actor_scheduler_host_v1 COMMAND oresforge_cooperative_actor_scheduler)
  set_tests_properties(forge_cooperative_actor_scheduler_host_v1 PROPERTIES TIMEOUT 90 LABELS "host-only;native-actor-continuations")
  add_executable(oresforge_coverage_scheduler_lifecycle verification/coverage_scheduler_lifecycle_test.cpp)
  target_include_directories(oresforge_coverage_scheduler_lifecycle PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_coverage_scheduler_lifecycle PRIVATE cxx_std_20)
  target_link_libraries(oresforge_coverage_scheduler_lifecycle PRIVATE oresforge_core Threads::Threads)
  add_test(NAME forge_coverage_scheduler_lifecycle_host_only COMMAND oresforge_coverage_scheduler_lifecycle)
  set_tests_properties(forge_coverage_scheduler_lifecycle_host_only PROPERTIES TIMEOUT 30)
endif()


# Source admission only: no claim of compiled AttoLang guest execution.
if(BUILD_TESTING)
  add_executable(oresforge_source_bidi_admission verification/source_bidi_admission_test.cpp)
  target_include_directories(oresforge_source_bidi_admission PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_source_bidi_admission PRIVATE cxx_std_20)
  add_test(NAME forge_source_bidi_admission_host COMMAND oresforge_source_bidi_admission)
  set_tests_properties(forge_source_bidi_admission_host PROPERTIES TIMEOUT 20)
endif()

# ---- atto-lang additions (kept in the ores-canonical reconciliation) ----
option(ATTO_FORGE_SANITIZERS "Use ASan and UBSan for native tests" ON)

add_library(atto_forge_checked_i64 INTERFACE)
target_include_directories(atto_forge_checked_i64 INTERFACE
  ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(atto_forge_checked_i64 INTERFACE cxx_std_20)

add_executable(native_call_slot_plan_test tests/native_call_slot_plan.cpp)
target_link_libraries(native_call_slot_plan_test PRIVATE oresforge_core)
target_compile_features(native_call_slot_plan_test PRIVATE cxx_std_20)
add_test(NAME native_call_slot_plan_test COMMAND native_call_slot_plan_test)

add_executable(module_names_test tests/module_names.cpp)
target_link_libraries(module_names_test PRIVATE oresforge_core)
target_compile_features(module_names_test PRIVATE cxx_std_20)
add_test(NAME module_names_test COMMAND module_names_test)
add_executable(callable_identity_lowering_test tests/callable_identity_lowering.cpp)
target_link_libraries(callable_identity_lowering_test PRIVATE oresforge_core)
target_compile_features(callable_identity_lowering_test PRIVATE cxx_std_20)
add_test(NAME callable_identity_lowering_test COMMAND callable_identity_lowering_test)
add_test(NAME callable_identity_native_guest COMMAND node "${CMAKE_CURRENT_SOURCE_DIR}/tests/callable_identity_native_guest.mjs" "$<TARGET_FILE:oresforge>")
set_tests_properties(callable_identity_native_guest PROPERTIES TIMEOUT 120 LABELS "compiler-native;scalar-identity")

add_executable(native_stack_envelope_model_test tests/native_stack_envelope_model.cpp)
target_include_directories(native_stack_envelope_model_test PRIVATE compiler)
target_compile_features(native_stack_envelope_model_test PRIVATE cxx_std_20)
add_test(NAME native_stack_envelope_model_test COMMAND native_stack_envelope_model_test)
add_executable(native_stack_envelope_compiler_test tests/native_stack_envelope_compiler.cpp)
target_link_libraries(native_stack_envelope_compiler_test PRIVATE oresforge_core)
target_compile_features(native_stack_envelope_compiler_test PRIVATE cxx_std_20)
add_test(NAME native_stack_envelope_compiler_test COMMAND native_stack_envelope_compiler_test)
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  add_executable(forge_linked_object_session_test tests/linked_object_session.cpp)
  target_link_libraries(forge_linked_object_session_test PRIVATE oresforge_core)
  target_compile_features(forge_linked_object_session_test PRIVATE cxx_std_20)
  add_test(NAME forge_linked_object_session_native COMMAND forge_linked_object_session_test)
  set_tests_properties(forge_linked_object_session_native PROPERTIES TIMEOUT 120 LABELS "experimental;compiled-guest;incremental")
endif()

add_executable(checked_i64_test tests/checked_i64.cpp)
target_link_libraries(checked_i64_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(checked_i64_test PRIVATE -Wall -Wextra -Werror -pedantic)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(checked_i64_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(checked_i64_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME checked_i64_test COMMAND checked_i64_test)

# Execute every case of the shared Java/JS numeric corpus against the real,
# exact-header Forge C++ primitives. This is HOST-ONLY arithmetic evidence;
# the separate shared_checked_i64_native_guests test builds actual .atto guests.
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/contracts/checked-i64-all-backends-v1/cases.tsv"
     ATTO_SHARED_I64_SHA256)
if(NOT ATTO_SHARED_I64_SHA256 STREQUAL
   "e56dfccea11757ff18fc72a81ba5d643380e69184ab309eedf45e1e7b940e133")
  message(FATAL_ERROR "shared checked-i64 corpus SHA-256 mismatch")
endif()
add_executable(shared_checked_i64_header_oracle_test
  tests/shared_checked_i64_header_oracle.cpp)
target_link_libraries(shared_checked_i64_header_oracle_test PRIVATE
  atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(shared_checked_i64_header_oracle_test PRIVATE
    -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(shared_checked_i64_header_oracle_test PRIVATE
      -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(shared_checked_i64_header_oracle_test PRIVATE
      -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME shared_checked_i64_header_oracle_test
  COMMAND shared_checked_i64_header_oracle_test
    "${CMAKE_CURRENT_SOURCE_DIR}/contracts/checked-i64-all-backends-v1/cases.tsv")

# Host-only ownership contract model: not a Forge guest compiler.
# Run sanitizer-backed native lifetime and concurrent weak-reference tests.
find_package(Threads REQUIRED)
add_executable(ownership_v1_test tests/ownership_v1.cpp)
target_link_libraries(ownership_v1_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  # Ensure assertions remain enabled even under -DCMAKE_BUILD_TYPE=Release.
  target_compile_options(ownership_v1_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(ownership_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(ownership_v1_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
if(MSVC)
  target_compile_options(ownership_v1_test PRIVATE /UNDEBUG)
endif()
add_test(NAME ownership_v1_test COMMAND ownership_v1_test)
# Deterministic native stress matrix: malformed graphs, exact budgets,
# concurrent region retirement and immovable in-place pin construction.
add_executable(ownership_stress_v1_test tests/ownership_stress_v1.cpp)
target_link_libraries(ownership_stress_v1_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(ownership_stress_v1_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(ownership_stress_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(ownership_stress_v1_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(ownership_stress_v1_test PRIVATE /UNDEBUG)
endif()
add_test(NAME ownership_stress_v1_test COMMAND ownership_stress_v1_test)


# Native bounded literal reader; host-only scalar primitive.
add_executable(decimal_i64_test tests/decimal_i64.cpp)
target_link_libraries(decimal_i64_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(decimal_i64_test PRIVATE -Wall -Wextra -Werror -pedantic)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(decimal_i64_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(decimal_i64_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME decimal_i64_test COMMAND decimal_i64_test)

# Host-only Result/Error parsing foundation, NOT compiled .atto guest evidence.
add_executable(result_int_parse_v1_test tests/result_int_parse_v1.cpp)
target_link_libraries(result_int_parse_v1_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(result_int_parse_v1_test PRIVATE -Wall -Wextra -Werror -pedantic)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(result_int_parse_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(result_int_parse_v1_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME result_int_parse_v1_test COMMAND result_int_parse_v1_test)

# Host-only bounded Error identity foundation, not a guest exception ABI.
add_executable(forge_error_arena_test verification/error_arena_test.cpp)
target_include_directories(forge_error_arena_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(forge_error_arena_test PRIVATE cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(forge_error_arena_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(forge_error_arena_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(forge_error_arena_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(forge_error_arena_test PRIVATE /UNDEBUG)
endif()
add_test(NAME forge_error_arena_host COMMAND forge_error_arena_test)
set_tests_properties(forge_error_arena_host PROPERTIES TIMEOUT 15 LABELS "host-only;error-representation")

# Host-only arithmetic status to Error identity bridge, not a guest ABI.
add_executable(forge_arithmetic_error_bridge_test verification/arithmetic_error_bridge_test.cpp)
target_include_directories(forge_arithmetic_error_bridge_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(forge_arithmetic_error_bridge_test PRIVATE cxx_std_20)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(forge_arithmetic_error_bridge_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(forge_arithmetic_error_bridge_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(forge_arithmetic_error_bridge_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(forge_arithmetic_error_bridge_test PRIVATE /UNDEBUG)
endif()
add_test(NAME forge_arithmetic_error_bridge_host COMMAND forge_arithmetic_error_bridge_test)
set_tests_properties(forge_arithmetic_error_bridge_host PROPERTIES TIMEOUT 15 LABELS "host-only;error-representation")

# Restricted native lexer has no Python or borrowed source buffers.
add_executable(scalar_lexer_test tests/scalar_lexer.cpp)
target_link_libraries(scalar_lexer_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(scalar_lexer_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(scalar_lexer_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(scalar_lexer_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME scalar_lexer_test COMMAND scalar_lexer_test)

# Typed compiler-only DATA graph planner (no executable pipe ABI yet).
# Keep assertions enabled and test under native sanitizers when requested.
add_executable(directed_pipe_plan_test tests/directed_pipe_plan.cpp)
target_link_libraries(directed_pipe_plan_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(directed_pipe_plan_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(directed_pipe_plan_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(directed_pipe_plan_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(directed_pipe_plan_test PRIVATE /UNDEBUG)
endif()
add_test(NAME directed_pipe_plan_test COMMAND directed_pipe_plan_test)

# Strict, bounded native scalar AST parser; no guest execution claim.
add_executable(scalar_parser_test tests/scalar_parser.cpp)
target_link_libraries(scalar_parser_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(scalar_parser_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(scalar_parser_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(scalar_parser_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME scalar_parser_test COMMAND scalar_parser_test)

# Deterministic bounded source-admission fuzz matrix: UTF-8 byte fragments,
# nested comment delimiters, ownership bangs and arbitrary token sequences.
# No native guest ABI or actor-runtime parity is claimed by this host test.
add_executable(scalar_lexer_parser_fuzz_test tests/scalar_lexer_parser_fuzz.cpp)
target_link_libraries(scalar_lexer_parser_fuzz_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(scalar_lexer_parser_fuzz_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(scalar_lexer_parser_fuzz_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(scalar_lexer_parser_fuzz_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(scalar_lexer_parser_fuzz_test PRIVATE /UNDEBUG)
endif()
add_test(NAME scalar_lexer_parser_fuzz_test COMMAND scalar_lexer_parser_fuzz_test)

# Checked native scalar AST evaluator: no guest execution claim.
add_executable(scalar_eval_test tests/scalar_eval.cpp)
target_link_libraries(scalar_eval_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(scalar_eval_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(scalar_eval_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(scalar_eval_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME scalar_eval_test COMMAND scalar_eval_test)

# Deterministic C++ emission from the bounded scalar AST.
add_executable(scalar_emit_test tests/scalar_emit.cpp)
target_link_libraries(scalar_emit_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(scalar_emit_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(scalar_emit_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(scalar_emit_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME scalar_emit_test COMMAND scalar_emit_test)

# Real compiled restricted scalar guests; no Python bootstrap.
add_executable(forge_scalar tools/forge_scalar.cpp)
target_link_libraries(forge_scalar PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(forge_scalar PRIVATE -Wall -Wextra -Werror -pedantic)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(forge_scalar PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(forge_scalar PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME scalar_guest_pipeline
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DSANITIZERS=${ATTO_FORGE_SANITIZERS}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/scalar-guests"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/scalar_guest.cmake")

add_test(NAME primitive_spellings
  COMMAND "${CMAKE_COMMAND}"
    "-DFORGE=$<TARGET_FILE:oresforge>"
    "-DSCALAR=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/primitive-spellings"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/primitive_spellings.cmake")
add_test(NAME int_width_conversion COMMAND "${CMAKE_COMMAND}"
    "-DSCALAR=$<TARGET_FILE:forge_scalar>"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/int-width-conversion"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/int_width_conversion.cmake")
add_test(NAME lazy_scalar_operators COMMAND "${CMAKE_COMMAND}"
    "-DSCALAR=$<TARGET_FILE:forge_scalar>"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/lazy-scalar-operators"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/lazy_scalar_operators.cmake")

# Executed generated-native-guest conformance corpus under GCC and Clang.
add_test(NAME scalar_guest_conformance
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DSANITIZERS=${ATTO_FORGE_SANITIZERS}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/scalar-conformance"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/scalar_conformance.cmake")

# The exact Java/JS/11-backend corpus is compiled to 15 restricted Forge native
# scalar guest binaries, not merely interpreted by host arithmetic functions.
add_test(NAME shared_checked_i64_native_guests
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DSANITIZERS=${ATTO_FORGE_SANITIZERS}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/shared-checked-i64-guests"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/shared_checked_i64_guests.cmake")

# Failed compiler inputs yield typed bounded diagnostics, no echoed source.
add_test(NAME scalar_cli_diagnostics
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/scalar-diagnostics"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/scalar_cli_diagnostics.cmake")

# Compiler builtins independently attest checked-i64 primitives at boundary
# and 100,000 deterministic high-entropy signed operand pairs.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_executable(checked_i64_oracle_test tests/checked_i64_oracle.cpp)
  target_link_libraries(checked_i64_oracle_test PRIVATE atto_forge_checked_i64)
  target_compile_options(checked_i64_oracle_test PRIVATE -Wall -Wextra -Werror -pedantic)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(checked_i64_oracle_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(checked_i64_oracle_test PRIVATE -fsanitize=address,undefined)
  endif()
  add_test(NAME checked_i64_oracle_test COMMAND checked_i64_oracle_test)
endif()

# Deterministic native emission verified with 48 compiled executable guests.
add_test(NAME scalar_guest_reproducibility
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DSANITIZERS=${ATTO_FORGE_SANITIZERS}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/scalar-reproducibility"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/scalar_reproducibility.cmake")

# Parse-only admission without output side effects.
add_test(NAME scalar_check_only
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/scalar-check"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/scalar_check.cmake")

# Bounded local Pointer<int> compiler-native guest parity. This runs real
# generated source under GCC/Clang and sanitizers, never a Python model.
add_executable(physical_layout_test tests/physical_layout.cpp)
target_link_libraries(physical_layout_test PRIVATE atto_forge_checked_i64)
if(MSVC)
  target_compile_options(physical_layout_test PRIVATE /UNDEBUG)
else()
  target_compile_options(physical_layout_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(physical_layout_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(physical_layout_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME physical_layout_test COMMAND physical_layout_test)

add_executable(placement_plan_budget_test tests/placement_plan_budget.cpp)
target_link_libraries(placement_plan_budget_test PRIVATE atto_forge_checked_i64)
if(MSVC)
  target_compile_options(placement_plan_budget_test PRIVATE /UNDEBUG)
else()
  target_compile_options(placement_plan_budget_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(placement_plan_budget_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(placement_plan_budget_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME placement_plan_budget_test COMMAND placement_plan_budget_test)


add_executable(array_layout_differential_test tests/array_layout_differential.cpp)
target_link_libraries(array_layout_differential_test PRIVATE atto_forge_checked_i64)
if(MSVC)
  target_compile_options(array_layout_differential_test PRIVATE /UNDEBUG)
else()
  target_compile_options(array_layout_differential_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(array_layout_differential_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(array_layout_differential_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME array_layout_differential_test COMMAND array_layout_differential_test)
set_tests_properties(array_layout_differential_test PROPERTIES TIMEOUT 20)

add_executable(array_layout_quota_profile_test tests/array_layout_quota_profile_test.cpp)
target_link_libraries(array_layout_quota_profile_test PRIVATE atto_forge_checked_i64)
if(MSVC)
  target_compile_options(array_layout_quota_profile_test PRIVATE /UNDEBUG)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(array_layout_quota_profile_test PRIVATE -Wall -Wextra -Werror -pedantic)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(array_layout_quota_profile_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(array_layout_quota_profile_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME array_layout_quota_profile_test COMMAND array_layout_quota_profile_test)
set_tests_properties(array_layout_quota_profile_test PROPERTIES TIMEOUT 60)

add_executable(grouped_array_layout_test tests/grouped_array_layout_test.cpp)
target_link_libraries(grouped_array_layout_test PRIVATE atto_forge_checked_i64)
if(MSVC)
  target_compile_options(grouped_array_layout_test PRIVATE /UNDEBUG)
else()
  target_compile_options(grouped_array_layout_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(grouped_array_layout_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(grouped_array_layout_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME grouped_array_layout_test COMMAND grouped_array_layout_test)
set_tests_properties(grouped_array_layout_test PROPERTIES TIMEOUT 60)

add_executable(grouped_quota_profile_test tests/grouped_quota_profile_test.cpp)
target_link_libraries(grouped_quota_profile_test PRIVATE atto_forge_checked_i64)
if(MSVC)
  target_compile_options(grouped_quota_profile_test PRIVATE /UNDEBUG)
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(grouped_quota_profile_test PRIVATE -Wall -Wextra -Werror -pedantic)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(grouped_quota_profile_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(grouped_quota_profile_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME grouped_quota_profile_test COMMAND grouped_quota_profile_test)
set_tests_properties(grouped_quota_profile_test PROPERTIES TIMEOUT 60)

add_executable(dual_reservation_ledger_test verification/dual_reservation_ledger_test.cpp)
target_include_directories(dual_reservation_ledger_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/runtime")
target_compile_features(dual_reservation_ledger_test PRIVATE cxx_std_20)
target_link_libraries(dual_reservation_ledger_test PRIVATE Threads::Threads)
add_test(NAME dual_reservation_ledger_test COMMAND dual_reservation_ledger_test)
set_tests_properties(dual_reservation_ledger_test PROPERTIES TIMEOUT 60)

add_executable(owned_reservation_test verification/owned_reservation_test.cpp)
target_include_directories(owned_reservation_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/runtime")
target_compile_features(owned_reservation_test PRIVATE cxx_std_20)
target_link_libraries(owned_reservation_test PRIVATE Threads::Threads)
add_test(NAME owned_reservation_test COMMAND owned_reservation_test)
set_tests_properties(owned_reservation_test PROPERTIES TIMEOUT 60)

add_executable(reservation_history_test verification/reservation_history_test.cpp)
target_include_directories(reservation_history_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/runtime")
target_compile_features(reservation_history_test PRIVATE cxx_std_20)
target_link_libraries(reservation_history_test PRIVATE Threads::Threads)
add_test(NAME reservation_history_test COMMAND reservation_history_test)
set_tests_properties(reservation_history_test PROPERTIES TIMEOUT 60)

find_package(Threads REQUIRED)
add_executable(parallel_layout_kernel_test tests/parallel_layout_kernel.cpp)
target_link_libraries(parallel_layout_kernel_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(MSVC)
  target_compile_options(parallel_layout_kernel_test PRIVATE /UNDEBUG)
else()
  target_compile_options(parallel_layout_kernel_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(parallel_layout_kernel_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(parallel_layout_kernel_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME parallel_layout_kernel_test COMMAND parallel_layout_kernel_test)
set_tests_properties(parallel_layout_kernel_test PROPERTIES TIMEOUT 60)

add_executable(grouped_parallel_kernel_test tests/grouped_parallel_kernel.cpp)
target_link_libraries(grouped_parallel_kernel_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(MSVC)
  target_compile_options(grouped_parallel_kernel_test PRIVATE /UNDEBUG)
else()
  target_compile_options(grouped_parallel_kernel_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(grouped_parallel_kernel_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(grouped_parallel_kernel_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME grouped_parallel_kernel_test COMMAND grouped_parallel_kernel_test)
set_tests_properties(grouped_parallel_kernel_test PROPERTIES TIMEOUT 60)

add_executable(parallel_partition_test tests/parallel_partition_test.cpp)
target_link_libraries(parallel_partition_test PRIVATE atto_forge_checked_i64)
if(MSVC)
  target_compile_options(parallel_partition_test PRIVATE /UNDEBUG)
else()
  target_compile_options(parallel_partition_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(parallel_partition_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(parallel_partition_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME parallel_partition_test COMMAND parallel_partition_test)
set_tests_properties(parallel_partition_test PROPERTIES TIMEOUT 60)

add_executable(fixed_tree_f64_test tests/fixed_tree_f64_test.cpp)
target_link_libraries(fixed_tree_f64_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(MSVC)
  target_compile_options(fixed_tree_f64_test PRIVATE /fp:strict /UNDEBUG)
else()
  target_compile_options(fixed_tree_f64_test PRIVATE -Wall -Wextra -Werror -pedantic -fno-fast-math -ffp-contract=off)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(fixed_tree_f64_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(fixed_tree_f64_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME fixed_tree_f64_test COMMAND fixed_tree_f64_test)
set_tests_properties(fixed_tree_f64_test PROPERTIES TIMEOUT 120)

add_executable(simd_pair_sum_test tests/simd_pair_sum_test.cpp)
target_link_libraries(simd_pair_sum_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(MSVC)
  target_compile_options(simd_pair_sum_test PRIVATE /fp:strict /UNDEBUG)
else()
  target_compile_options(simd_pair_sum_test PRIVATE -Wall -Wextra -Werror -pedantic -fno-fast-math -ffp-contract=off)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(simd_pair_sum_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(simd_pair_sum_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME simd_pair_sum_test COMMAND simd_pair_sum_test)
set_tests_properties(simd_pair_sum_test PROPERTIES TIMEOUT 120)

add_executable(simd_pair_sum_test-scalar tests/simd_pair_sum_test.cpp)
target_link_libraries(simd_pair_sum_test-scalar PRIVATE atto_forge_checked_i64 Threads::Threads)
if(MSVC)
  target_compile_options(simd_pair_sum_test-scalar PRIVATE /fp:strict /UNDEBUG)
else()
  target_compile_options(simd_pair_sum_test-scalar PRIVATE -Wall -Wextra -Werror -pedantic -fno-fast-math -ffp-contract=off)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(simd_pair_sum_test-scalar PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(simd_pair_sum_test-scalar PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME simd_pair_sum_test-scalar COMMAND simd_pair_sum_test-scalar)
set_tests_properties(simd_pair_sum_test-scalar PROPERTIES TIMEOUT 120)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang" AND UNIX)
    add_test(NAME fixed_tree_strict_fp_compile
        COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/tests/strict_fp_compile.sh"
            "${CMAKE_CXX_COMPILER}" "${CMAKE_CURRENT_SOURCE_DIR}/include" "atto/simd_pair_sum.hpp")
    set_tests_properties(fixed_tree_strict_fp_compile PROPERTIES TIMEOUT 60)
endif()
target_compile_definitions(simd_pair_sum_test-scalar PRIVATE ATTO_PAIR_SUM_SCALAR_ONLY)

add_executable(pointer_local_typed_test tests/pointer_local_typed.cpp)
target_link_libraries(pointer_local_typed_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(pointer_local_typed_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(pointer_local_typed_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(pointer_local_typed_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(pointer_local_typed_test PRIVATE /UNDEBUG)
endif()
add_test(NAME pointer_local_typed_test COMMAND pointer_local_typed_test)
add_executable(reusable_slot_verifier_test tests/reusable_slot_verifier.cpp)
target_link_libraries(reusable_slot_verifier_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(reusable_slot_verifier_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(reusable_slot_verifier_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(reusable_slot_verifier_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(reusable_slot_verifier_test PRIVATE /UNDEBUG)
endif()
add_test(NAME reusable_slot_verifier_test COMMAND reusable_slot_verifier_test)
add_test(NAME pointer_local_native_guests
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DSANITIZERS=${ATTO_FORGE_SANITIZERS}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/pointer-local-guests"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/pointer_local_guest.cmake")


# Proxy actor receipt semantics: isolated native HOST MODEL, not guest IPC.
add_executable(proxy_receipt_gate_v1_test tests/proxy_receipt_gate_v1.cpp)
target_link_libraries(proxy_receipt_gate_v1_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(proxy_receipt_gate_v1_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(proxy_receipt_gate_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(proxy_receipt_gate_v1_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME proxy_receipt_gate_v1_test COMMAND proxy_receipt_gate_v1_test)

# Per-message mailbox ticket stress: trusted HOST MODEL only.
add_executable(proxy_mailbox_ticket_v1_test tests/proxy_mailbox_ticket_v1.cpp)
target_link_libraries(proxy_mailbox_ticket_v1_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(proxy_mailbox_ticket_v1_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(proxy_mailbox_ticket_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(proxy_mailbox_ticket_v1_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME proxy_mailbox_ticket_v1_test COMMAND proxy_mailbox_ticket_v1_test)


# Host-only SocketBroker proof: real local TCP sockets, no guest admission.
# Linux is the tested SO_PROTOCOL/socket identity profile; never expose
# this trusted interface through unverified guest FFI.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(socket_broker_v1_test tests/socket_broker_v1.cpp)
  target_link_libraries(socket_broker_v1_test PRIVATE atto_forge_checked_i64 Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(socket_broker_v1_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(socket_broker_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options(socket_broker_v1_test PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
  add_test(NAME socket_broker_v1_test COMMAND socket_broker_v1_test)
endif()

# Opt-in shared polling/execution host substrate. Not source-actor qualification.
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  enable_language(C)
  if(NOT CMAKE_C_COMPILER_ID STREQUAL CMAKE_CXX_COMPILER_ID)
    message(FATAL_ERROR "Reactor timer tests require matching C and C++ compiler families; set CC and CXX consistently")
  endif()
  find_package(Threads REQUIRED)
  add_executable(ores-shared-reactor-pool-test verification/shared_reactor_pool_test.cpp
    shared/oreslang/runtime/NativeTimerWheel.c)
  target_include_directories(ores-shared-reactor-pool-test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime" "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(ores-shared-reactor-pool-test PRIVATE cxx_std_17 c_std_11)
  target_compile_options(ores-shared-reactor-pool-test PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Werror -UNDEBUG>)
  target_link_libraries(ores-shared-reactor-pool-test PRIVATE Threads::Threads)
  add_test(NAME shared_reactor_pool_host COMMAND ores-shared-reactor-pool-test)
  set_tests_properties(shared_reactor_pool_host PROPERTIES TIMEOUT 30)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|aarch64|arm64)$")
    add_test(NAME forge_reactor_timer_native_dispatch
      COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/verification/reactor-timer-native-dispatch.sh"
        "$<TARGET_FILE:oresforge>" "${CMAKE_C_COMPILER}" "${CMAKE_CXX_COMPILER}")
    set_tests_properties(forge_reactor_timer_native_dispatch PROPERTIES TIMEOUT 60)
  endif()
  add_executable(ores-shared-worker-layout-benchmark verification/shared_worker_layout_benchmark.cpp)
  target_compile_features(ores-shared-worker-layout-benchmark PRIVATE cxx_std_17)
  target_link_libraries(ores-shared-worker-layout-benchmark PRIVATE Threads::Threads)
endif()

# Explicit shared counted-ready AOT frontend headers.
target_include_directories(oresforge PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/shared)

# The shared counted-ready CLI is opt-in; its native guests are mandatory in Linux CTest.
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_test(NAME oresforge_shared_counted_ready_native
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/verification/test-counted-ready-shared-native.sh"
      "$<TARGET_FILE:oresforge>" "${CMAKE_CURRENT_SOURCE_DIR}/contracts/counted-ready-v1")
  set_tests_properties(oresforge_shared_counted_ready_native PROPERTIES TIMEOUT 240)
endif()

# The shared select-arms corpus runs on the Forge IR interpreter on every host.
if(BUILD_TESTING)
  find_program(ATTO_SELECT_ARMS_NODE node)
  if(ATTO_SELECT_ARMS_NODE)
    add_test(NAME oresforge_select_arms_v1_corpus
      COMMAND "${ATTO_SELECT_ARMS_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/select_arms_v1/check-corpus.mjs"
        "$<TARGET_FILE:oresforge>" --select-arms-v1 run)
    set_tests_properties(oresforge_select_arms_v1_corpus PROPERTIES TIMEOUT 120)
  endif()
endif()

# Closed allocation optimization profile; not a general guest heap proof.
if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_executable(oresforge_escape_analysis_tests verification/escape_analysis_tests.cpp)
  add_executable(oresforge_alloc_source_tests verification/alloc_experiment_tests.cpp)
  foreach(target IN ITEMS oresforge_escape_analysis_tests oresforge_alloc_source_tests)
    target_include_directories(${target} PRIVATE .)
    target_compile_features(${target} PRIVATE cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${target} PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
    endif()
  endforeach()
  add_test(NAME oresforge_escape_candidate_analysis COMMAND oresforge_escape_analysis_tests)
  add_test(NAME oresforge_closed_allocation_source COMMAND oresforge_alloc_source_tests)
  add_test(NAME oresforge_allocation_cli_admission COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/optimization_cli_admission.py" "$<TARGET_FILE:oresforge>")
  set_tests_properties(oresforge_escape_candidate_analysis oresforge_closed_allocation_source oresforge_allocation_cli_admission PROPERTIES TIMEOUT 60)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
    add_test(NAME oresforge_closed_native_default_allocation COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/native_alloc_executable.py" "$<TARGET_FILE:oresforge>")
    set_tests_properties(oresforge_closed_native_default_allocation PROPERTIES TIMEOUT 180)
  endif()
endif()

# Host/compiler-analysis regression only; not compiled guest evidence.
if(BUILD_TESTING)
  add_executable(atto_runtime_parking_effects_test tests/runtime_parking_effects.cpp)
  target_include_directories(atto_runtime_parking_effects_test PRIVATE .)
  target_compile_features(atto_runtime_parking_effects_test PRIVATE cxx_std_20)
  add_test(NAME atto_runtime_parking_effects COMMAND atto_runtime_parking_effects_test)
endif()

# Shared native scalar retry/undo primitive (host-only; no guest qualification).
if(BUILD_TESTING)
  add_executable(oresforge_reversible_scalar_turn_v1 tests/reversible_scalar_turn_v1_test.cpp)
  target_include_directories(oresforge_reversible_scalar_turn_v1 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_features(oresforge_reversible_scalar_turn_v1 PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_reversible_scalar_turn_v1 PRIVATE -Wall -Wextra -Werror -pedantic)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(oresforge_reversible_scalar_turn_v1 PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
      target_link_options(oresforge_reversible_scalar_turn_v1 PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
  add_test(NAME forge_reversible_scalar_turn_host_only COMMAND oresforge_reversible_scalar_turn_v1)
  set_tests_properties(forge_reversible_scalar_turn_host_only PROPERTIES TIMEOUT 20 LABELS "host-only")
endif()


# Host-owned logical metering seam (not a source-guest sandbox or compiler
# instrumentation). Always include it in the ordinary portable CTest matrix.
if(BUILD_TESTING)
  add_executable(oresforge_cooperation_budget_host
    verification/cooperation_budget_test.cpp)
  target_include_directories(oresforge_cooperation_budget_host PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_cooperation_budget_host PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_cooperation_budget_host PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME forge_cooperation_budget_host_v1
    COMMAND oresforge_cooperation_budget_host)
  set_tests_properties(forge_cooperation_budget_host_v1 PROPERTIES
    TIMEOUT 10 LABELS "host-only;cooperation-budget")
endif()

# Pure host wire-codec parity for event-sourced commands. Not guest execution.
if(BUILD_TESTING)
  add_executable(oresforge_durable_command_wire_v1
    verification/durable_command_wire_v1_test.cpp)
  target_include_directories(oresforge_durable_command_wire_v1 PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_durable_command_wire_v1 PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_durable_command_wire_v1 PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME oresforge_durable_command_wire_host_v1
    COMMAND oresforge_durable_command_wire_v1)
  set_tests_properties(oresforge_durable_command_wire_host_v1 PROPERTIES TIMEOUT 20)
endif()


# Trusted SQLite event-sourced command inbox host substrate (not guest execution).
if(BUILD_TESTING)
  find_package(SQLite3 QUIET)
  find_package(OpenSSL QUIET COMPONENTS Crypto)
  if(SQLite3_FOUND AND OpenSSL_FOUND)
    foreach(kind command_inbox snapshot snapshot_provider)
      set(target "oresforge_durable_${kind}_v1")
      add_executable(${target} verification/durable_${kind}_v1_test.cpp)
      target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
      target_compile_features(${target} PRIVATE cxx_std_20)
      if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
      endif()
      target_link_libraries(${target} PRIVATE SQLite::SQLite3 OpenSSL::Crypto)
      add_test(NAME "${target}_host" COMMAND ${target})
      set_tests_properties("${target}_host" PROPERTIES TIMEOUT 120)
    endforeach()
  else()
    message(STATUS "SQLite3 or OpenSSL Crypto missing: Forge durable host tests NOT EXECUTED")
  endif()
endif()

# UDP source-model success is not a native socket lowering capability.
# Compiler check-only must reject raw UDP and preserve generated outputs.
add_test(NAME scalar_udp_raw_socket_failclosed
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/udp-failclosed"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/udp_failclosed.cmake")

if(BUILD_TESTING)
  # Host-only batching reference: does not prove source-level guest preemption.
  add_executable(oresforge_batched_checkpoint_host verification/batched_checkpoint_v1_test.cpp)
  target_include_directories(oresforge_batched_checkpoint_host PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_batched_checkpoint_host PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_batched_checkpoint_host PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_batched_checkpoint_host COMMAND oresforge_batched_checkpoint_host)
  add_executable(oresforge_batched_checkpoint_model verification/batched_checkpoint_v1_model_test.cpp)
  target_include_directories(oresforge_batched_checkpoint_model PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_batched_checkpoint_model PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_batched_checkpoint_model PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME oresforge_batched_checkpoint_model COMMAND oresforge_batched_checkpoint_model)
  set_tests_properties(oresforge_batched_checkpoint_model PROPERTIES TIMEOUT 15)
  set_tests_properties(oresforge_batched_checkpoint_host PROPERTIES TIMEOUT 15)

endif()

if(BUILD_TESTING)
  add_executable(oresforge_actor_access_v1_host_test
    tests/actor_isolation_access_v1_test.cpp)
  target_include_directories(oresforge_actor_access_v1_host_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_actor_access_v1_host_test PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_access_v1_host_test PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME actor_access_v1_host_gate
    COMMAND oresforge_actor_access_v1_host_test)
endif()

if(BUILD_TESTING)

# Trusted-host TenantVM dispatch admission gate; untrusted guest execution
# remains UNSUPPORTED until independently proven sandbox confinement.
add_executable(tenant_dispatch_gate_v1_test tests/tenant_dispatch_gate_v1.cpp)
target_link_libraries(tenant_dispatch_gate_v1_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(tenant_dispatch_gate_v1_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(tenant_dispatch_gate_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(tenant_dispatch_gate_v1_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(tenant_dispatch_gate_v1_test PRIVATE /UNDEBUG)
endif()
add_test(NAME tenant_dispatch_gate_v1_test COMMAND tenant_dispatch_gate_v1_test)


# Stage-0 real WebAssembly memory isolation experiment.
# Compile restricted scalar .atto source using the actual checked parser into
# zero-import, fixed-memory WebAssembly. This does NOT enable hostile actor
# execution in the normal Forge dispatcher or certify a native sandbox.
option(ATTO_FORGE_WASM_CAGE_PROBE "Build and test real-engine stage-0 Wasm cage" OFF)
if(ATTO_FORGE_WASM_CAGE_PROBE)
  find_program(ATTO_FORGE_NODE_EXECUTABLE node REQUIRED)
  add_executable(scalar_wasm_fixture_v1 tests/scalar_wasm_fixture_v1.cpp)
  target_link_libraries(scalar_wasm_fixture_v1 PRIVATE atto_forge_checked_i64)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(scalar_wasm_fixture_v1 PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(scalar_wasm_fixture_v1 PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
      target_link_options(scalar_wasm_fixture_v1 PRIVATE -fsanitize=address,undefined)
    endif()
  elseif(MSVC)
    target_compile_options(scalar_wasm_fixture_v1 PRIVATE /UNDEBUG)
  endif()
  add_test(NAME scalar_wasm_fixture_v1
    COMMAND $<TARGET_FILE:scalar_wasm_fixture_v1> "${CMAKE_CURRENT_BINARY_DIR}/tenant-wasm-v1")
  set_tests_properties(scalar_wasm_fixture_v1 PROPERTIES FIXTURES_SETUP tenant_wasm_v1)
  add_test(NAME tenant_wasm_v1_engine
    COMMAND "${CMAKE_COMMAND}" -E env
      "ATTO_GUEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/tenant-wasm-v1"
      "${ATTO_FORGE_NODE_EXECUTABLE}" --test
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/tenant_wasm_v1.test.mjs")
  set_tests_properties(tenant_wasm_v1_engine PROPERTIES FIXTURES_REQUIRED tenant_wasm_v1)
endif()
endif()

if(BUILD_TESTING)
  add_executable(oresforge_demand_mailbox_port_tests
    verification/demand_mailbox_port_test.cpp)
  target_include_directories(oresforge_demand_mailbox_port_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(oresforge_demand_mailbox_port_tests PRIVATE oresforge_core Threads::Threads)
  target_compile_features(oresforge_demand_mailbox_port_tests PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_demand_mailbox_port_tests PRIVATE
      -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME forge_demand_mailbox_port_host
    COMMAND oresforge_demand_mailbox_port_tests)
  set_tests_properties(forge_demand_mailbox_port_host PROPERTIES TIMEOUT 20)
endif()

# Regressions for the merged source-owned scalar export admission path.
if(BUILD_TESTING)
  add_executable(oresforge_scalar_export_entrypoint tests/scalar_export_entrypoint.cpp)
  target_link_libraries(oresforge_scalar_export_entrypoint PRIVATE oresforge_core)
  add_test(NAME oresforge_scalar_export_entrypoint COMMAND oresforge_scalar_export_entrypoint)
endif()

if(BUILD_TESTING)

# ByteBuffer v1 native endian/bounds primitive (host-only, not Atto guest).
add_executable(byte_buffer_v1_test tests/byte_buffer_v1.cpp)
target_link_libraries(byte_buffer_v1_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(byte_buffer_v1_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(byte_buffer_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(byte_buffer_v1_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(byte_buffer_v1_test PRIVATE /UNDEBUG)
endif()
add_test(NAME byte_buffer_v1_test COMMAND byte_buffer_v1_test)

# Compare complete canonical source bytes before any native build.
# Expected SHA-256 values are from atto-common-source PR #30.
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/include/atto/tenant_bytes_v1.hpp" ATTO_SHARED_ALLOC_HEADER_SHA)
file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/tests/tenant_bytes_v1.cpp" ATTO_SHARED_ALLOC_TEST_SHA)
if(NOT ATTO_SHARED_ALLOC_HEADER_SHA STREQUAL "4dfa5e8cf73b54c4877c9e423db57355f15b4fb1595d2ded293c97862b334769" OR
   NOT ATTO_SHARED_ALLOC_TEST_SHA STREQUAL "768e9baba9ac6ded2c81e1256fa6e60cf50333a1ec8bcdac7d6dd4732d2e802d")
  message(FATAL_ERROR "SHARED_ATTO_ALLOC_SOURCE_DRIFT: sync exact reviewed common-source bytes")
endif()

# Shared C++20 host reference snapshot, pinned to atto-common-source #30; production libraries remain backend-owned.
# No Atto guest/runtime/TenantVM certification is implied by this CTest.
add_executable(tenant_bytes_v1_test tests/tenant_bytes_v1.cpp)
target_link_libraries(tenant_bytes_v1_test PRIVATE atto_forge_checked_i64 Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(tenant_bytes_v1_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(tenant_bytes_v1_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(tenant_bytes_v1_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(tenant_bytes_v1_test PRIVATE /UNDEBUG)
endif()
add_test(NAME tenant_bytes_v1_test COMMAND tenant_bytes_v1_test)

option(ATTO_FORGE_EXPERIMENTAL_ALLOC_GUEST "Build experimental trusted host allocation guest compiler" OFF)
if(ATTO_FORGE_EXPERIMENTAL_ALLOC_GUEST)
# Experimental .atto allocation guest compiler; NOT canonical .atto stdlib linking.
add_executable(forge_alloc tools/forge_alloc.cpp)
target_link_libraries(forge_alloc PRIVATE atto_forge_checked_i64 Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(forge_alloc PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(forge_alloc PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(forge_alloc PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME alloc_guest_v1_compiled
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DSANITIZERS=${ATTO_FORGE_SANITIZERS}"
    "-DFORGE_ALLOC=$<TARGET_FILE:forge_alloc>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/alloc-v1-guests"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/alloc_guest_v1.cmake")
endif()
endif()

# Checked frame budget host reference; no physical stack or guest containment certification.
if(BUILD_TESTING)
  add_executable(checked_frame_budget_host_test verification/checked_frame_budget_host_test.cpp)
  target_include_directories(checked_frame_budget_host_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(checked_frame_budget_host_test PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(checked_frame_budget_host_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(checked_frame_budget_host_test PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
      target_link_options(checked_frame_budget_host_test PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
  add_test(NAME checked_frame_budget_host_v1 COMMAND checked_frame_budget_host_test)
  set_tests_properties(checked_frame_budget_host_v1 PROPERTIES TIMEOUT 20 LABELS "host-only")
endif()

if(BUILD_TESTING)
  # Interpreter-only cooperation metering: no guest actor or native suspension claim.
  add_executable(oresforge_batched_cooperation verification/batched_cooperation_test.cpp)
  target_link_libraries(oresforge_batched_cooperation PRIVATE oresforge_core)
  add_test(NAME oresforge_batched_cooperation_host
    COMMAND oresforge_batched_cooperation)
  set_tests_properties(oresforge_batched_cooperation_host PROPERTIES TIMEOUT 15)
endif()

if(BUILD_TESTING)
  add_executable(unsafe_lexer_test tests/unsafe_lexer_test.cpp)
  target_link_libraries(unsafe_lexer_test PRIVATE atto_forge_checked_i64)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(unsafe_lexer_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(unsafe_lexer_test PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
      target_link_options(unsafe_lexer_test PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
  add_test(NAME unsafe_lexer_token_boundary COMMAND unsafe_lexer_test)
endif()

# Host-only CPU region and execution-graph reference, not guest GPU or Future lowering.
if(BUILD_TESTING)
  find_package(Threads REQUIRED)
  foreach(test_name IN ITEMS dop_owned_f32_v1_test execution_graph_v1_admission_security_test execution_graph_v1_test dop_owned_graph_v1_test)
    add_executable(${test_name} verification/${test_name}.cpp)
    target_include_directories(${test_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(${test_name} PRIVATE cxx_std_20)
    target_link_libraries(${test_name} PRIVATE Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${test_name} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
      if(ATTO_FORGE_SANITIZERS)
        target_compile_options(${test_name} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
        target_link_options(${test_name} PRIVATE -fsanitize=address,undefined)
      endif()
    endif()
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 60 LABELS "host-only")
  endforeach()
endif()

# Host-only physical credits; this cannot grant guest actor parallelism.
if(BUILD_TESTING)
  find_package(Threads REQUIRED)
  add_executable(oresforge_actor_turn_credits verification/actor_turn_credits.cpp)
  target_include_directories(oresforge_actor_turn_credits PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_actor_turn_credits PRIVATE cxx_std_20)
  target_link_libraries(oresforge_actor_turn_credits PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_actor_turn_credits PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(oresforge_actor_turn_credits PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
      target_link_options(oresforge_actor_turn_credits PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
  add_test(NAME oresforge_actor_physical_turn_credits COMMAND oresforge_actor_turn_credits)
  set_tests_properties(oresforge_actor_physical_turn_credits PROPERTIES TIMEOUT 60 LABELS "host-only")
endif()

# Explicit binary64-pair runtime ABI; no guest complex128 lowering.
target_sources(oresforge_core PRIVATE runtime/complex128.cpp)
if(BUILD_TESTING)
  add_executable(oresforge_complex128_host_test verification/complex128_host_test.cpp runtime/complex128.cpp)
  target_include_directories(oresforge_complex128_host_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_complex128_host_test PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_complex128_host_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(oresforge_complex128_host_test PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
      target_link_options(oresforge_complex128_host_test PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
  add_test(NAME forge_complex128_host_abi COMMAND oresforge_complex128_host_test)
  set_tests_properties(forge_complex128_host_abi PROPERTIES TIMEOUT 15 LABELS "host-only")
endif()

if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
  add_test(NAME forge_static_generic_identity_native
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/verification/verify-static-generic-identity.sh" "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_static_generic_identity_native PROPERTIES TIMEOUT 120 LABELS "compiled-guest;restricted-generics")
endif()

if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  enable_language(C)
  add_executable(forge_c_heap_authority_exhaustion verification/actor_heap_authority_exhaustion_test.c)
  target_compile_features(forge_c_heap_authority_exhaustion PRIVATE c_std_11)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(forge_c_heap_authority_exhaustion PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(forge_c_heap_authority_exhaustion PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
      target_link_options(forge_c_heap_authority_exhaustion PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
  add_test(NAME forge_c_heap_authority_exhaustion COMMAND forge_c_heap_authority_exhaustion)
  set_tests_properties(forge_c_heap_authority_exhaustion PROPERTIES TIMEOUT 20 LABELS "host-only;actor-isolation")

  # Native scalar heap retirement parity; independent of compiled guest coverage.
  find_package(Threads REQUIRED)
  add_executable(forge_c_heap_concurrent_retirement
    verification/actor_heap_concurrent_retirement.c
    runtime/arena/ActorOwnedI64Heap.c)
  target_include_directories(forge_c_heap_concurrent_retirement PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(forge_c_heap_concurrent_retirement PRIVATE c_std_11)
  target_link_libraries(forge_c_heap_concurrent_retirement PRIVATE Threads::Threads)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(forge_c_heap_concurrent_retirement PRIVATE -Wall -Wextra -Wpedantic -Werror)
    if(ATTO_FORGE_SANITIZERS)
      target_compile_options(forge_c_heap_concurrent_retirement PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
      target_link_options(forge_c_heap_concurrent_retirement PRIVATE -fsanitize=address,undefined)
    endif()
  endif()
  add_test(NAME forge_c_heap_concurrent_retirement COMMAND forge_c_heap_concurrent_retirement)
  set_tests_properties(forge_c_heap_concurrent_retirement PROPERTIES TIMEOUT 60 LABELS "host-only;actor-isolation")
endif()

if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME forge_optional_formal_order_source_gate
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/optional_formal_order_source_gate.py" --compiler "$<TARGET_FILE:oresforge>")
  set_tests_properties(forge_optional_formal_order_source_gate PROPERTIES TIMEOUT 90)
endif()

# Fixed-size provenance only, not callback scheduler authority or guest async lowering.
if(BUILD_TESTING)
  find_package(Threads REQUIRED)
  foreach(test_name IN ITEMS execution_callback_context_test callback_provenance_adversarial_test)
    add_executable(${test_name} verification/${test_name}.cpp)
    target_include_directories(${test_name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_features(${test_name} PRIVATE cxx_std_20)
    target_link_libraries(${test_name} PRIVATE Threads::Threads)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${test_name} PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
      if(ATTO_FORGE_SANITIZERS)
        target_compile_options(${test_name} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
        target_link_options(${test_name} PRIVATE -fsanitize=address,undefined)
      endif()
    endif()
    add_test(NAME ${test_name} COMMAND ${test_name})
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 20 LABELS "host-only")
  endforeach()
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_test(NAME forge_callback_source_expected_reject
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/execution_context_callback_source_gate.py"
      --compiler "$<TARGET_FILE:oresforge>"
      --fixture "${CMAKE_CURRENT_SOURCE_DIR}/verification/fixtures/execution-context-callbacks/v1/callback_sync_resolve.ores")
  set_tests_properties(forge_callback_source_expected_reject PROPERTIES TIMEOUT 45)
endif()

if(BUILD_TESTING)
  add_test(NAME forge_namespace_lifecycle_admission
    COMMAND "${CMAKE_COMMAND}" "-DCOMPILER=$<TARGET_FILE:oresforge>" "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/namespace-lifecycle" -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/namespace_lifecycle_parity.cmake")
  set_tests_properties(forge_namespace_lifecycle_admission PROPERTIES TIMEOUT 80)
endif()

if(BUILD_TESTING)
  add_executable(forge_critical_suspends_admission verification/critical_suspends_admission.cpp)
  target_link_libraries(forge_critical_suspends_admission PRIVATE oresforge_core)
  add_test(NAME forge_critical_suspends_admission COMMAND forge_critical_suspends_admission)
  set_tests_properties(forge_critical_suspends_admission PROPERTIES TIMEOUT 20)
endif()


# Current scalar collection admission and historical #36 fixture recovery.
add_test(NAME scalar_collection_admission_recovery
  COMMAND "${CMAKE_COMMAND}" "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DFORGE=$<TARGET_FILE:forge_scalar>" "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/collection-admission-recovery"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/collection_admission_recovery.cmake")
set_tests_properties(scalar_collection_admission_recovery PROPERTIES TIMEOUT 90)


# Bounded typed pattern host reference; not guest compilation or parity.
add_executable(typed_pattern_fragment_test tests/typed_pattern_fragment.cpp)
target_link_libraries(typed_pattern_fragment_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(typed_pattern_fragment_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(typed_pattern_fragment_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(typed_pattern_fragment_test PRIVATE -fsanitize=address,undefined)
  endif()
elseif(MSVC)
  target_compile_options(typed_pattern_fragment_test PRIVATE /UNDEBUG)
endif()
add_test(NAME typed_pattern_fragment_test COMMAND typed_pattern_fragment_test)
set_tests_properties(typed_pattern_fragment_test PROPERTIES TIMEOUT 60 LABELS "host-only;pattern")


# Isolated list-pattern source-to-C++ candidate; not production CLI admission.
add_executable(list_pattern_candidate_driver tests/list_pattern_candidate_driver.cpp)
target_link_libraries(list_pattern_candidate_driver PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(list_pattern_candidate_driver PRIVATE -Wall -Wextra -Werror -pedantic)
endif()
if(Python3_EXECUTABLE)
  add_test(NAME list_pattern_candidate_shared_guests COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/verification/list_pattern_candidate_shared.py"
    --driver "$<TARGET_FILE:list_pattern_candidate_driver>" --cxx "${CMAKE_CXX_COMPILER}")
  set_tests_properties(list_pattern_candidate_shared_guests PROPERTIES TIMEOUT 300 LABELS "candidate;native;pattern")
endif()

# Explicit production List-pattern profile, with independent admission controls.
if(BUILD_TESTING AND Python3_EXECUTABLE)
  add_test(NAME list_pattern_cli_shared_guests COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_SOURCE_DIR}/verification/list_pattern_candidate_shared.py"
    --driver "$<TARGET_FILE:forge_scalar>" --cxx "${CMAKE_CXX_COMPILER}" --production-cli)
  set_tests_properties(list_pattern_cli_shared_guests PROPERTIES TIMEOUT 300 LABELS "native;pattern;opt-in")
endif()


# Historical frontend regression suite retained during #43 reconciliation.
add_executable(list_pattern_frontend_test tests/list_pattern_frontend.cpp)
target_link_libraries(list_pattern_frontend_test PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(list_pattern_frontend_test PRIVATE -Wall -Wextra -Werror -pedantic -UNDEBUG)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(list_pattern_frontend_test PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(list_pattern_frontend_test PRIVATE -fsanitize=address,undefined)
  endif()
endif()
add_test(NAME list_pattern_frontend_test COMMAND list_pattern_frontend_test)
set_tests_properties(list_pattern_frontend_test PROPERTIES TIMEOUT 60 LABELS "host-only;pattern")

# Focused allocation-avoiding continuation host regression (not guest parity).
if(BUILD_TESTING)
    find_package(Threads REQUIRED)
  add_executable(oresforge_select_continuation_admission_host
    verification/native_select_continuation_admission_test.cpp)
  target_include_directories(oresforge_select_continuation_admission_host PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(oresforge_select_continuation_admission_host PRIVATE cxx_std_20)
  target_compile_options(oresforge_select_continuation_admission_host PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Werror>)
  target_link_libraries(oresforge_select_continuation_admission_host PRIVATE Threads::Threads)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
    target_compile_definitions(oresforge_select_continuation_admission_host PRIVATE ATTO_LINKER_ALLOC_PROBE=1)
    target_compile_options(oresforge_select_continuation_admission_host PRIVATE -fno-builtin)
    target_link_options(oresforge_select_continuation_admission_host PRIVATE
      -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc
      -Wl,--wrap=aligned_alloc -Wl,--wrap=posix_memalign)
  endif()
  add_test(NAME oresforge_select_continuation_admission_host COMMAND oresforge_select_continuation_admission_host)
  set_tests_properties(oresforge_select_continuation_admission_host PROPERTIES TIMEOUT 60 LABELS "host-only;continuation;allocation")
endif()

# Native FIFO identity and sampled concurrent history host regressions.
if(BUILD_TESTING)
    find_package(Threads REQUIRED)
    foreach(case IN ITEMS ring_identity concurrent_history)
        set(target "oresforge-native-fifo-${case}")
        add_executable(${target} verification/native_channel_${case}_test.cpp)
        target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
        target_compile_features(${target} PRIVATE cxx_std_20)
        target_link_libraries(${target} PRIVATE Threads::Threads)
        target_compile_options(${target} PRIVATE
            $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Werror>)
        add_test(NAME native_fifo_${case}_host COMMAND ${target})
        set_tests_properties(native_fifo_${case}_host PROPERTIES TIMEOUT 120 LABELS "host-only;fifo")
    endforeach()
endif()

# Selectable channel lifetime and ordering host regressions.
if(BUILD_TESTING)
    find_package(Threads REQUIRED)
  add_executable(oresforge_selectable_channel_lifetime
    verification/native_selectable_channel_lifetime_test.cpp)
  target_include_directories(oresforge_selectable_channel_lifetime PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(oresforge_selectable_channel_lifetime PRIVATE cxx_std_17)
  target_link_libraries(oresforge_selectable_channel_lifetime PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_selectable_channel_lifetime PRIVATE -Wall -Wextra -Wpedantic -Werror -UNDEBUG)
  endif()
  add_test(NAME forge_selectable_channel_lifetime_host COMMAND oresforge_selectable_channel_lifetime)
  set_tests_properties(forge_selectable_channel_lifetime_host PROPERTIES TIMEOUT 30)

  add_executable(oresforge_selectable_channel_order verification/native_selectable_channel_order_test.cpp)
  target_include_directories(oresforge_selectable_channel_order PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(oresforge_selectable_channel_order PRIVATE cxx_std_17)
  target_compile_options(oresforge_selectable_channel_order PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Werror -UNDEBUG>)
  target_link_libraries(oresforge_selectable_channel_order PRIVATE Threads::Threads)
  add_test(NAME forge_selectable_channel_order_host COMMAND oresforge_selectable_channel_order)
  set_tests_properties(forge_selectable_channel_order_host PROPERTIES TIMEOUT 30)

  add_executable(oresforge_selectable_channel_batch verification/native_selectable_channel_batch_test.cpp)
  target_include_directories(oresforge_selectable_channel_batch PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(oresforge_selectable_channel_batch PRIVATE cxx_std_17)
  target_compile_options(oresforge_selectable_channel_batch PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Werror -UNDEBUG>)
  target_link_libraries(oresforge_selectable_channel_batch PRIVATE Threads::Threads)
  add_test(NAME forge_selectable_channel_batch_host COMMAND oresforge_selectable_channel_batch)
  set_tests_properties(forge_selectable_channel_batch_host PROPERTIES TIMEOUT 60)
endif()

# Experimental host-only compact scalar chain profile; explicit native regression.
add_executable(compact_scalar_chain_test tests/compact_scalar_chain.cpp)
target_link_libraries(compact_scalar_chain_test PRIVATE oresforge_core)
target_compile_features(compact_scalar_chain_test PRIVATE cxx_std_20)

add_executable(zorde_compact_inventory tests/zorde_compact_inventory.cpp)
target_link_libraries(zorde_compact_inventory PRIVATE oresforge_core)
target_compile_features(zorde_compact_inventory PRIVATE cxx_std_20)

add_executable(compact_binding_sequence_test tests/compact_binding_sequence.cpp)
target_link_libraries(compact_binding_sequence_test PRIVATE oresforge_core)
target_compile_features(compact_binding_sequence_test PRIVATE cxx_std_20)

add_executable(compact_call_immediate_test tests/compact_call_immediate.cpp)
target_link_libraries(compact_call_immediate_test PRIVATE oresforge_core)
target_compile_features(compact_call_immediate_test PRIVATE cxx_std_20)

# Restricted independent functional-pipeline Atto frontend. The preexisting
# forge_scalar syntax and its 100+ oracle/execution cases are unchanged.
add_executable(forge_functional tools/forge_functional.cpp)
target_link_libraries(forge_functional PRIVATE atto_forge_checked_i64)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(forge_functional PRIVATE -Wall -Wextra -Werror -pedantic)
  if(ATTO_FORGE_SANITIZERS)
    target_compile_options(forge_functional PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(forge_functional PRIVATE -fsanitize=address,undefined)
  endif()
endif()

# Compiled native guests, diagnostics, tuple-stage and publication controls.
# Real C++ object/native execution, not host-only scalar evaluator tests.
add_test(NAME functional_pipeline_guests
  COMMAND "${CMAKE_COMMAND}"
    "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DCXX=${CMAKE_CXX_COMPILER}"
    "-DSANITIZERS=${ATTO_FORGE_SANITIZERS}"
    "-DFORGE=$<TARGET_FILE:forge_functional>"
    "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/functional-pipeline-guests"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/functional_pipelines.cmake")

# Native host-only projection, constructed checked-domain ASTs; no guest proof.
if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_executable(forge_index_scalar_body_model verification/index_scalar_body_model.cpp)
  target_include_directories(forge_index_scalar_body_model PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(forge_index_scalar_body_model PRIVATE cxx_std_20)
  if(ATTO_FORGE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(forge_index_scalar_body_model PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all)
    target_link_options(forge_index_scalar_body_model PRIVATE -fsanitize=address,undefined)
  endif()
  add_test(NAME forge_index_scalar_body_model_v1
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/verification/index_scalar_body_oracle.py" "$<TARGET_FILE:forge_index_scalar_body_model>")
  set_tests_properties(forge_index_scalar_body_model_v1 PROPERTIES TIMEOUT 45 LABELS "host-only;index")
endif()

if(BUILD_TESTING)
  add_executable(oresforge_trap_option_status_test tests/trap_option_status_test.cpp)
  target_include_directories(oresforge_trap_option_status_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_features(oresforge_trap_option_status_test PRIVATE cxx_std_20)
  target_compile_definitions(oresforge_trap_option_status_test PRIVATE ATTO_FORGE_PRODUCTION_TYPES=1)
  add_test(NAME forge_trap_option_status_mapping COMMAND oresforge_trap_option_status_test)
  set_tests_properties(forge_trap_option_status_mapping PROPERTIES TIMEOUT 30 LABELS "host-only")
endif()

# Bounded host-native transition replay; not guest/scheduler qualification.
if(BUILD_TESTING)
  find_package(Threads REQUIRED)
  add_executable(native_continuation_transition_replay_test verification/native_continuation_transition_replay_test.cpp)
  target_include_directories(native_continuation_transition_replay_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(native_continuation_transition_replay_test PRIVATE cxx_std_20)
  target_link_libraries(native_continuation_transition_replay_test PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(native_continuation_transition_replay_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME native_continuation_transition_replay_test COMMAND native_continuation_transition_replay_test)
  set_tests_properties(native_continuation_transition_replay_test PROPERTIES TIMEOUT 120 LABELS "host-only;continuation;refinement")
  add_executable(research_continuation_trace_test tests/research_continuation_trace_test.cpp)
  target_include_directories(research_continuation_trace_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(research_continuation_trace_test PRIVATE cxx_std_20)
  target_link_libraries(research_continuation_trace_test PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(research_continuation_trace_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME research_continuation_trace_test COMMAND research_continuation_trace_test)
  set_tests_properties(research_continuation_trace_test PROPERTIES TIMEOUT 120 LABELS "host-only;continuation;refinement")
  add_executable(research_continuation_history_test tests/research_continuation_history_test.cpp)
  target_include_directories(research_continuation_history_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(research_continuation_history_test PRIVATE cxx_std_20)
  target_link_libraries(research_continuation_history_test PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(research_continuation_history_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME research_continuation_history_test COMMAND research_continuation_history_test)
  set_tests_properties(research_continuation_history_test PROPERTIES TIMEOUT 120 LABELS "host-only;continuation;linearizability")
  foreach(target IN ITEMS continuation_lifetime_reference continuation_lifetime_reference_ndebug)
    add_executable(${target} verification/formal/continuation_lifetime_v1.cpp)
    target_compile_features(${target} PRIVATE cxx_std_20)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
  endforeach()
  target_compile_definitions(continuation_lifetime_reference_ndebug PRIVATE NDEBUG)
  add_test(NAME continuation_lifetime_v1 COMMAND continuation_lifetime_reference lifetime)
  add_test(NAME continuation_lifetime_v1_optimized COMMAND continuation_lifetime_reference_ndebug lifetime)
  add_test(NAME continuation_reclamation_progress_v1 COMMAND continuation_lifetime_reference progress)
  add_test(NAME continuation_reclamation_progress_v1_optimized COMMAND continuation_lifetime_reference_ndebug progress)
  set_tests_properties(continuation_lifetime_v1 continuation_lifetime_v1_optimized
    continuation_reclamation_progress_v1 continuation_reclamation_progress_v1_optimized
    PROPERTIES TIMEOUT 60 LABELS "host-only;continuation;formal")
  # Preserve the preexisting Forge CTest aliases.
  add_test(NAME continuation_lifetime_model_v1 COMMAND continuation_lifetime_reference lifetime)
  add_test(NAME continuation_lifetime_model_v1_optimized COMMAND continuation_lifetime_reference_ndebug lifetime)
  set_tests_properties(continuation_lifetime_model_v1 continuation_lifetime_model_v1_optimized
    PROPERTIES TIMEOUT 30 LABELS "formal-model;continuation")
endif()


# Two-operation host race histories; no claim of general scheduler refinement.
if(BUILD_TESTING)
  find_package(Threads REQUIRED)
  add_executable(native_continuation_races_test verification/native_continuation_races_test.cpp)
  target_include_directories(native_continuation_races_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared")
  target_compile_features(native_continuation_races_test PRIVATE cxx_std_20)
  target_link_libraries(native_continuation_races_test PRIVATE Threads::Threads)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(native_continuation_races_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME native_continuation_races_test COMMAND native_continuation_races_test)
  set_tests_properties(native_continuation_races_test PROPERTIES TIMEOUT 120 LABELS "host-only;continuation;concurrency")
endif()

# Bounded host DATA transport codec (no guest lowering).
add_executable(forge_actor_adt_data_wire_v1_test tests/actor_adt_data_wire_v1_test.cpp)
target_include_directories(forge_actor_adt_data_wire_v1_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
set_target_properties(forge_actor_adt_data_wire_v1_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME forge_actor_adt_data_wire_v1_test COMMAND forge_actor_adt_data_wire_v1_test)

if(BUILD_TESTING)
  add_executable(oresforge_constructor_rank_test tests/constructor_delegation_rank_test.cpp)
  target_compile_features(oresforge_constructor_rank_test PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_constructor_rank_test PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_constructor_rank_host_only COMMAND oresforge_constructor_rank_test)
  add_executable(oresforge_constructor_init_reference tests/constructor_initialization_reference_test.cpp)
  target_compile_features(oresforge_constructor_init_reference PRIVATE cxx_std_17)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_constructor_init_reference PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_constructor_init_host_only COMMAND oresforge_constructor_init_reference)
endif()

# Exact wire-size boundaries through the actual checked CFG exporter API.
if(BUILD_TESTING)
  add_executable(oresforge_index_cfg_receipt_boundary verification/index_cfg_receipt_boundary_test.cpp)
  target_link_libraries(oresforge_index_cfg_receipt_boundary PRIVATE oresforge_core)
  target_include_directories(oresforge_index_cfg_receipt_boundary PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  add_test(NAME forge_index_cfg_receipt_boundary COMMAND oresforge_index_cfg_receipt_boundary)
  set_tests_properties(forge_index_cfg_receipt_boundary PROPERTIES TIMEOUT 60 LABELS "host-only;compiler-native")
endif()

option(ATTO_SQLITE_NATIVE_HOST_V1 "Build pinned SQLite host reference" OFF)
if(ATTO_SQLITE_NATIVE_HOST_V1)
  add_subdirectory(runtime/sqlite-host)
endif()

# Bounded native typed AI decoder and request lifecycle: host-only, not
# guest compilation or parity. Exercises include/atto/ai/typed_decode_v1.hpp
# (262,381 assertions) including allocation-free decoding and bounded
# lifecycle histories; see tests/typed_ai_native_v1_test.cpp.
if(BUILD_TESTING)
  add_executable(oresforge_typed_ai_native_v1_test tests/typed_ai_native_v1_test.cpp)
  target_include_directories(oresforge_typed_ai_native_v1_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_features(oresforge_typed_ai_native_v1_test PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_typed_ai_native_v1_test PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_typed_ai_native_v1_host_only COMMAND oresforge_typed_ai_native_v1_test)
  set_tests_properties(forge_typed_ai_native_v1_host_only PROPERTIES TIMEOUT 60 LABELS "host-only;typed-ai")
endif()

# Shared schema IR consumption: host-only. Parses canonical descriptor
# JSON from atto-typed-ai-schema-ir, recomputes the FNV-1a digest, and
# lowers fields into a decoder Plan; see include/atto/ai/schema_ir_v1.hpp
# and tests/typed_ai_schema_ir_v1_test.cpp.
if(BUILD_TESTING)
  add_executable(oresforge_typed_ai_schema_ir_v1_test tests/typed_ai_schema_ir_v1_test.cpp)
  target_include_directories(oresforge_typed_ai_schema_ir_v1_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/include")
  target_compile_features(oresforge_typed_ai_schema_ir_v1_test PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_typed_ai_schema_ir_v1_test PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_typed_ai_schema_ir_v1_host_only COMMAND oresforge_typed_ai_schema_ir_v1_test)
  set_tests_properties(forge_typed_ai_schema_ir_v1_host_only PROPERTIES TIMEOUT 60 LABELS "host-only;typed-ai")
endif()

# Finite positive ontology candidate: host verifier only, not guest lowering.
if(BUILD_TESTING)
  add_executable(oresforge_ontology_typed_domains_v1_test tests/ontology_typed_domains_v1_test.cpp)
  target_include_directories(oresforge_ontology_typed_domains_v1_test PRIVATE include/atto/ontology)
  target_compile_features(oresforge_ontology_typed_domains_v1_test PRIVATE cxx_std_20)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(oresforge_ontology_typed_domains_v1_test PRIVATE -Wall -Wextra -Wconversion -Wpedantic -Werror)
  endif()
  add_test(NAME forge_ontology_typed_domains_v1_host_only COMMAND oresforge_ontology_typed_domains_v1_test)
  set_tests_properties(forge_ontology_typed_domains_v1_host_only PROPERTIES TIMEOUT 60 LABELS "host-only;ontology")
endif()
