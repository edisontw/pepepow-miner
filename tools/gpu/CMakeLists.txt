cmake_minimum_required(VERSION 3.24)

# Visual Studio's CUDA build customization reads CudaToolkitDir from MSBuild
# project globals. Set it before project() so CMake's CUDA compiler
# try-compile inherits the same Toolkit root as the real targets.
if(WIN32 AND CMAKE_GENERATOR MATCHES "^Visual Studio")
  if(NOT CUDAToolkit_ROOT AND DEFINED ENV{CUDA_PATH})
    set(CUDAToolkit_ROOT "$ENV{CUDA_PATH}")
  endif()
  if(CUDAToolkit_ROOT)
    list(APPEND CMAKE_VS_GLOBALS "CudaToolkitDir=${CUDAToolkit_ROOT}/")
  endif()
  list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES CMAKE_VS_GLOBALS)
endif()

project(pepepow_cuda_device_probe LANGUAGES CXX CUDA)

include(CTest)
find_package(CUDAToolkit 13.3 REQUIRED)

option(PEPEPOW_CUDA_CORRECTNESS_TESTS
  "Build the CUDA batch contract and pinned-Core CPU recheck tests" OFF)
option(PEPEPOW_CUDA_HOOHASH_STAGE_TESTS
  "Build the first HooHash CUDA stage and pinned-Core BLAKE3 oracle" OFF)
option(PEPEPOW_CUDA_CORE_MATRIX_ORACLE_TESTS
  "Build the pinned-Core HooHash PRNG and matrix intermediate oracle" OFF)
option(PEPEPOW_CUDA_MATRIX_STAGE_TESTS
  "Build and compare the CUDA HooHash matrix-generation stage" OFF)
option(PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS
  "Build bounded Core/OpenLibm versus CUDA FP64 transform diagnostics" OFF)
option(PEPEPOW_CUDA_FULL_DIGEST_TESTS
  "Build the experimental CUDA full HooHash V110 digest parity stage" OFF)
option(PEPEPOW_CUDA_FULL_DIGEST_10000_TESTS
  "Run the bounded 10,000-nonce CUDA full-digest parity test" OFF)
option(PEPEPOW_CUDA_ZERO_VECTOR_SKIP_TESTS
  "Build and test the opt-in exact zero-vector skip CUDA digest engine" OFF)
option(PEPEPOW_CUDA_Q28_RNE_TESTS
  "Build and test the experimental Q28 round-to-even CUDA digest engine" OFF)
option(PEPEPOW_CUDA_Q28_ZERO_SKIP_TESTS
  "Build and test the experimental Q28 RNE engine with exact zero-vector skipping" OFF)
option(PEPEPOW_CUDA_Q22_MOD32_ENGINE
  "Build the experimental modular Q22 RNE CUDA digest engine" OFF)
option(PEPEPOW_CUDA_Q24_RNE_ENGINE
  "Build the experimental Q24 RNE CUDA digest engine" OFF)
option(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28_TESTS
  "Build and test the Q22 to Q28 to strict interval-fallback CUDA engine" OFF)
option(PEPEPOW_CUDA_FP64_SIMPLE_LUT_TESTS
  "Build and test strict FP64 with exact simple-branch LUT and zero-vector skipping" OFF)
option(PEPEPOW_CUDA_INTEGER_SELECTOR_TESTS
  "Build and test exact integer FP64 selector predicate with simple LUT and zero skipping" OFF)
option(PEPEPOW_CUDA_BLAKE3_MIDSTATE_TESTS
  "Build and test BLAKE3 nonce midstate reuse with strict FP64 LUT and zero skipping" OFF)
option(PEPEPOW_CUDA_BOUNDED_SEARCH_TESTS
  "Build the opt-in bounded CUDA nonce search engine and Core candidate-recheck contract" OFF)
option(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS
  "Inject bounded CUDA allocation/event failures in the test-only search helper" OFF)
set(PEPEPOW_CPU_ORACLE "" CACHE FILEPATH
  "Path to pepepow-kat built against the pinned PEPEPOW Core/OpenLibm reference")
set(PEPEPOW_CORE_SOURCE_DIR "" CACHE PATH
  "Path to the exact pinned PEPEPOW Core source for stage-level BLAKE3 tests")
set(PEPEPOW_OPENLIBM_SOURCE_DIR "" CACHE PATH
  "Path to the clean, pinned OpenLibm source checkout used by the transform oracle")
set(PEPEPOW_OPENLIBM_LIBRARY "" CACHE FILEPATH
  "Path to the static library built from the pinned OpenLibm source")
set(PEPEPOW_TRANSFORM_ORACLE_COMPILER "" CACHE FILEPATH
  "GCC/Clang executable used to build a CPU oracle linked to pinned OpenLibm")
set(PEPEPOW_CORE_EXPECTED_SHA "bc08108ceccd957c79040dc7fedc1d56d8d47f97" CACHE STRING
  "Required pinned PEPEPOW Core source commit for CUDA stage tests")
set(PEPEPOW_CUDA_TEST_ARCHITECTURE "75" CACHE STRING
  "CUDA architecture used by the short nonce-coverage test kernel")
if(PEPEPOW_CUDA_FULL_DIGEST_TESTS AND NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS)
  message(FATAL_ERROR
    "PEPEPOW_CUDA_FULL_DIGEST_TESTS requires PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS and its pinned Core/OpenLibm oracle setup")
endif()
if(PEPEPOW_CUDA_FULL_DIGEST_10000_TESTS AND NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS)
  message(FATAL_ERROR
    "PEPEPOW_CUDA_FULL_DIGEST_10000_TESTS requires PEPEPOW_CUDA_FULL_DIGEST_TESTS")
endif()
if(PEPEPOW_CUDA_ZERO_VECTOR_SKIP_TESTS AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_ZERO_VECTOR_SKIP_TESTS requires full-digest tests, transform diagnostics, and BUILD_TESTING=ON")
endif()
if(PEPEPOW_CUDA_Q28_RNE_TESTS AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_Q28_RNE_TESTS requires full-digest tests, transform diagnostics, and BUILD_TESTING=ON")
endif()
if(PEPEPOW_CUDA_Q28_ZERO_SKIP_TESTS AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_Q28_ZERO_SKIP_TESTS requires full-digest tests, transform diagnostics, and BUILD_TESTING=ON")
endif()
if((PEPEPOW_CUDA_Q22_MOD32_ENGINE OR PEPEPOW_CUDA_Q24_RNE_ENGINE) AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS))
  message(FATAL_ERROR
    "Q22 and Q24 research engines require full-digest tests and transform diagnostics")
endif()
if(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28_TESTS AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_ADAPTIVE_Q22_Q28_TESTS requires full-digest tests, transform diagnostics, and BUILD_TESTING=ON")
endif()
if(PEPEPOW_CUDA_FP64_SIMPLE_LUT_TESTS AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_FP64_SIMPLE_LUT_TESTS requires full-digest tests, transform diagnostics, and BUILD_TESTING=ON")
endif()
if(PEPEPOW_CUDA_INTEGER_SELECTOR_TESTS AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_INTEGER_SELECTOR_TESTS requires full-digest tests, transform diagnostics, and BUILD_TESTING=ON")
endif()
if(PEPEPOW_CUDA_BLAKE3_MIDSTATE_TESTS AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_BLAKE3_MIDSTATE_TESTS requires full-digest tests, transform diagnostics, and BUILD_TESTING=ON")
endif()
if(PEPEPOW_CUDA_BOUNDED_SEARCH_TESTS AND
   (NOT PEPEPOW_CUDA_FULL_DIGEST_TESTS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_BOUNDED_SEARCH_TESTS requires PEPEPOW_CUDA_FULL_DIGEST_TESTS and BUILD_TESTING=ON")
endif()
if(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS AND
   (NOT PEPEPOW_CUDA_BOUNDED_SEARCH_TESTS OR NOT BUILD_TESTING))
  message(FATAL_ERROR
    "PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS requires PEPEPOW_CUDA_BOUNDED_SEARCH_TESTS and BUILD_TESTING=ON")
endif()
if(BUILD_TESTING)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
endif()

# CMake reports the nvcc component version (for example, 13.3.73), while
# version.json carries the CUDA Toolkit release (for example, 13.3.1).
set(PEPEPOW_CUDA_TOOLKIT_RELEASE "${CUDAToolkit_VERSION}")
set(_pepepow_cuda_root "${CUDAToolkit_ROOT}")
if(NOT _pepepow_cuda_root AND CUDAToolkit_BIN_DIR)
  get_filename_component(_pepepow_cuda_root "${CUDAToolkit_BIN_DIR}" DIRECTORY)
endif()
if(_pepepow_cuda_root AND EXISTS "${_pepepow_cuda_root}/version.json")
  file(READ "${_pepepow_cuda_root}/version.json" _pepepow_cuda_version_json)
  string(JSON _pepepow_cuda_release ERROR_VARIABLE _pepepow_cuda_json_error
    GET "${_pepepow_cuda_version_json}" cuda version)
  if(NOT _pepepow_cuda_json_error)
    set(PEPEPOW_CUDA_TOOLKIT_RELEASE "${_pepepow_cuda_release}")
  endif()
endif()

function(configure_cuda_probe_target target)
  target_compile_features(${target} PRIVATE cxx_std_17)
  target_compile_definitions(${target} PRIVATE
    "PEPEPOW_CUDA_TOOLKIT_VERSION=\"${PEPEPOW_CUDA_TOOLKIT_RELEASE}\"")
  target_link_libraries(${target} PRIVATE CUDA::cudart)
  set_target_properties(${target} PROPERTIES
    CUDA_ARCHITECTURES OFF
    CUDA_RUNTIME_LIBRARY Shared
    CUDA_STANDARD 17
    CUDA_STANDARD_REQUIRED ON)
endfunction()

add_executable(pepepow-cuda-device-probe cuda_device_probe.cu)
configure_cuda_probe_target(pepepow-cuda-device-probe)

if(PEPEPOW_CUDA_CORRECTNESS_TESTS)
  if(NOT BUILD_TESTING)
    message(FATAL_ERROR "PEPEPOW_CUDA_CORRECTNESS_TESTS requires BUILD_TESTING=ON")
  endif()
  if(NOT PEPEPOW_CPU_ORACLE OR NOT EXISTS "${PEPEPOW_CPU_ORACLE}")
    message(FATAL_ERROR
      "Set PEPEPOW_CPU_ORACLE to the real pinned-Core pepepow-kat executable")
  endif()

  add_executable(pepepow-cuda-batch-coverage cuda_batch_coverage.cu)
  configure_cuda_probe_target(pepepow-cuda-batch-coverage)
  target_include_directories(pepepow-cuda-batch-coverage PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
  set_target_properties(pepepow-cuda-batch-coverage PROPERTIES
    CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")

  add_executable(pepepow-cuda-target-boundary-test
    ../../tests/test_cuda_target_boundaries.cpp)
  target_compile_features(pepepow-cuda-target-boundary-test PRIVATE cxx_std_17)
  target_include_directories(pepepow-cuda-target-boundary-test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
  add_test(NAME cuda_target_boundary_contract
    COMMAND "$<TARGET_FILE:pepepow-cuda-target-boundary-test>")

  add_test(NAME cuda_correctness_cpu_oracle_and_batch_contract
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_correctness_harness.py"
            --oracle "${PEPEPOW_CPU_ORACLE}"
            --coverage-probe "$<TARGET_FILE:pepepow-cuda-batch-coverage>")
  set_tests_properties(cuda_correctness_cpu_oracle_and_batch_contract
    PROPERTIES TIMEOUT 30)
endif()

if(PEPEPOW_CUDA_HOOHASH_STAGE_TESTS)
  if(NOT BUILD_TESTING)
    message(FATAL_ERROR "PEPEPOW_CUDA_HOOHASH_STAGE_TESTS requires BUILD_TESTING=ON")
  endif()
  if(NOT CMAKE_C_COMPILER_LOADED)
    enable_language(C)
  endif()
  if(NOT PEPEPOW_CORE_SOURCE_DIR OR
     NOT EXISTS "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3.c" OR
     NOT EXISTS "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_dispatch.c" OR
     NOT EXISTS "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_portable.c")
    message(FATAL_ERROR
      "Set PEPEPOW_CORE_SOURCE_DIR to pinned PEPEPOW Core source containing BLAKE3")
  endif()

  set(_pepepow_cuda_core_pinned_sha "bc08108ceccd957c79040dc7fedc1d56d8d47f97")
  if(NOT PEPEPOW_CORE_EXPECTED_SHA STREQUAL _pepepow_cuda_core_pinned_sha)
    message(FATAL_ERROR
      "CUDA BLAKE3 stage requires PEPEPOW Core ${_pepepow_cuda_core_pinned_sha}")
  endif()
  find_package(Git REQUIRED)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" -C "${PEPEPOW_CORE_SOURCE_DIR}" rev-parse --verify HEAD
    RESULT_VARIABLE _pepepow_core_git_result
    OUTPUT_VARIABLE _pepepow_core_actual_sha
    ERROR_VARIABLE _pepepow_core_git_error
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT _pepepow_core_git_result EQUAL 0 OR
     NOT _pepepow_core_actual_sha STREQUAL _pepepow_cuda_core_pinned_sha)
    message(FATAL_ERROR
      "CUDA BLAKE3 stage requires clean pinned Core HEAD ${_pepepow_cuda_core_pinned_sha}; got '${_pepepow_core_actual_sha}' (${_pepepow_core_git_error})")
  endif()
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" -C "${PEPEPOW_CORE_SOURCE_DIR}" status --porcelain --untracked-files=all
    RESULT_VARIABLE _pepepow_core_status_result
    OUTPUT_VARIABLE _pepepow_core_dirty
    ERROR_VARIABLE _pepepow_core_status_error
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT _pepepow_core_status_result EQUAL 0 OR
     NOT _pepepow_core_dirty STREQUAL "")
    message(FATAL_ERROR
      "CUDA BLAKE3 stage requires a clean pinned Core checkout (${_pepepow_core_status_error}): ${_pepepow_core_dirty}")
  endif()

  add_library(pepepow-core-blake3-reference STATIC
    "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3.c"
    "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_dispatch.c"
    "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_portable.c")
  target_include_directories(pepepow-core-blake3-reference PUBLIC
    "${PEPEPOW_CORE_SOURCE_DIR}/src")
  set_target_properties(pepepow-core-blake3-reference PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)

  add_executable(pepepow-hoohash-blake3-cpu-oracle blake3_cpu_oracle.c)
  target_link_libraries(pepepow-hoohash-blake3-cpu-oracle PRIVATE
    pepepow-core-blake3-reference)

  add_executable(pepepow-cuda-hoohash-blake3-stage
    cuda_hoohash_blake3_stage.cu)
  configure_cuda_probe_target(pepepow-cuda-hoohash-blake3-stage)
  set_target_properties(pepepow-cuda-hoohash-blake3-stage PROPERTIES
    CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")

  add_test(NAME hoohash_blake3_stage_full_digest_parity
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_blake3_stage.py"
            --oracle "$<TARGET_FILE:pepepow-hoohash-blake3-cpu-oracle>"
            --device-stage "$<TARGET_FILE:pepepow-cuda-hoohash-blake3-stage>")
  set_tests_properties(hoohash_blake3_stage_full_digest_parity
    PROPERTIES TIMEOUT 30)
endif()

if(PEPEPOW_CUDA_CORE_MATRIX_ORACLE_TESTS)
  if(NOT BUILD_TESTING OR NOT PEPEPOW_CUDA_HOOHASH_STAGE_TESTS)
    message(FATAL_ERROR
      "PEPEPOW_CUDA_CORE_MATRIX_ORACLE_TESTS requires BUILD_TESTING and PEPEPOW_CUDA_HOOHASH_STAGE_TESTS")
  endif()

  add_executable(pepepow-hoohash-matrix-core-oracle
    hoohash_matrix_core_oracle.c)
  target_compile_definitions(pepepow-hoohash-matrix-core-oracle PRIVATE
    "PEPEPOW_CORE_HOOHASH_C_PATH=\"${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/hoohash/hoohash.c\"")
  target_include_directories(pepepow-hoohash-matrix-core-oracle PRIVATE
    "${PEPEPOW_CORE_SOURCE_DIR}/src")
  target_link_libraries(pepepow-hoohash-matrix-core-oracle PRIVATE
    pepepow-core-blake3-reference)
  set_target_properties(pepepow-hoohash-matrix-core-oracle PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)
  if(MSVC)
    target_compile_options(pepepow-hoohash-matrix-core-oracle PRIVATE /fp:strict)
  else()
    target_compile_options(pepepow-hoohash-matrix-core-oracle PRIVATE
      -fno-fast-math -ffp-contract=off)
  endif()
  if(UNIX)
    target_link_libraries(pepepow-hoohash-matrix-core-oracle PRIVATE m)
  endif()

  add_test(NAME hoohash_pinned_core_matrix_oracle_contract
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_core_matrix_oracle.py"
            --oracle "$<TARGET_FILE:pepepow-hoohash-matrix-core-oracle>"
            --blake3-oracle "$<TARGET_FILE:pepepow-hoohash-blake3-cpu-oracle>")
  set_tests_properties(hoohash_pinned_core_matrix_oracle_contract
    PROPERTIES TIMEOUT 90)
endif()

if(PEPEPOW_CUDA_MATRIX_STAGE_TESTS)
  if(NOT BUILD_TESTING OR NOT PEPEPOW_CUDA_CORE_MATRIX_ORACLE_TESTS)
    message(FATAL_ERROR
      "PEPEPOW_CUDA_MATRIX_STAGE_TESTS requires BUILD_TESTING and PEPEPOW_CUDA_CORE_MATRIX_ORACLE_TESTS")
  endif()

  add_executable(pepepow-cuda-hoohash-matrix-stage
    cuda_hoohash_matrix_stage.cu)
  configure_cuda_probe_target(pepepow-cuda-hoohash-matrix-stage)
  target_compile_options(pepepow-cuda-hoohash-matrix-stage PRIVATE
    "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>")
  set_target_properties(pepepow-cuda-hoohash-matrix-stage PROPERTIES
    CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")

  add_test(NAME hoohash_cuda_matrix_full_intermediate_parity
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_matrix_stage.py"
            --oracle "$<TARGET_FILE:pepepow-hoohash-matrix-core-oracle>"
            --blake3-oracle "$<TARGET_FILE:pepepow-hoohash-blake3-cpu-oracle>"
            --device-stage "$<TARGET_FILE:pepepow-cuda-hoohash-matrix-stage>")
  set_tests_properties(hoohash_cuda_matrix_full_intermediate_parity
    PROPERTIES TIMEOUT 90)
endif()

if(PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS)
  if(NOT BUILD_TESTING OR NOT PEPEPOW_CUDA_HOOHASH_STAGE_TESTS OR
     NOT PEPEPOW_CUDA_CORE_MATRIX_ORACLE_TESTS OR
     NOT PEPEPOW_CUDA_MATRIX_STAGE_TESTS)
    message(FATAL_ERROR
      "PEPEPOW_CUDA_TRANSFORM_DIAGNOSTICS requires the pinned-Core BLAKE3, matrix oracle, and CUDA matrix stages")
  endif()
  if(NOT PEPEPOW_OPENLIBM_SOURCE_DIR OR
     NOT EXISTS "${PEPEPOW_OPENLIBM_SOURCE_DIR}/include/openlibm_math.h")
    message(FATAL_ERROR
      "Set PEPEPOW_OPENLIBM_SOURCE_DIR to the pinned OpenLibm source checkout")
  endif()
  if(NOT PEPEPOW_OPENLIBM_LIBRARY OR
     NOT EXISTS "${PEPEPOW_OPENLIBM_LIBRARY}")
    message(FATAL_ERROR
      "Set PEPEPOW_OPENLIBM_LIBRARY to the static library built from pinned OpenLibm")
  endif()

  set(_pepepow_openlibm_pinned_sha "9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d")
  find_package(Git REQUIRED)
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" -C "${PEPEPOW_OPENLIBM_SOURCE_DIR}" rev-parse --verify HEAD
    RESULT_VARIABLE _pepepow_openlibm_git_result
    OUTPUT_VARIABLE _pepepow_openlibm_actual_sha
    ERROR_VARIABLE _pepepow_openlibm_git_error
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT _pepepow_openlibm_git_result EQUAL 0 OR
     NOT _pepepow_openlibm_actual_sha STREQUAL _pepepow_openlibm_pinned_sha)
    message(FATAL_ERROR
      "Transform diagnostics require pinned OpenLibm ${_pepepow_openlibm_pinned_sha}; got '${_pepepow_openlibm_actual_sha}' (${_pepepow_openlibm_git_error})")
  endif()
  execute_process(
    COMMAND "${GIT_EXECUTABLE}" -C "${PEPEPOW_OPENLIBM_SOURCE_DIR}" status --porcelain --untracked-files=all
    RESULT_VARIABLE _pepepow_openlibm_status_result
    OUTPUT_VARIABLE _pepepow_openlibm_dirty
    ERROR_VARIABLE _pepepow_openlibm_status_error
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT _pepepow_openlibm_status_result EQUAL 0 OR
     NOT _pepepow_openlibm_dirty STREQUAL "")
    message(FATAL_ERROR
      "Transform diagnostics require a clean pinned OpenLibm checkout (${_pepepow_openlibm_status_error}): ${_pepepow_openlibm_dirty}")
  endif()

  if(PEPEPOW_TRANSFORM_ORACLE_COMPILER)
    set(_pepepow_transform_oracle_compiler
      "${PEPEPOW_TRANSFORM_ORACLE_COMPILER}")
  else()
    unset(_pepepow_transform_oracle_compiler CACHE)
    unset(_pepepow_transform_oracle_compiler)
    find_program(_pepepow_transform_oracle_compiler NAMES gcc clang)
  endif()
  if(NOT _pepepow_transform_oracle_compiler)
    message(FATAL_ERROR
      "Set PEPEPOW_TRANSFORM_ORACLE_COMPILER to GCC or Clang; the pinned OpenLibm oracle must not resolve through the host CRT")
  endif()
  get_filename_component(_pepepow_transform_compiler_dir
    "${_pepepow_transform_oracle_compiler}" DIRECTORY)

  file(TO_CMAKE_PATH
    "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/hoohash/hoohash.c"
    _pepepow_core_hoohash_source)
  set(_pepepow_transform_oracle
    "${CMAKE_CURRENT_BINARY_DIR}/pepepow-hoohash-transform-core-oracle${CMAKE_EXECUTABLE_SUFFIX}")
  add_custom_target(pepepow-hoohash-transform-core-oracle-build ALL
    COMMAND "${CMAKE_COMMAND}" -E env
      "PATH=${_pepepow_transform_compiler_dir}"
      "${_pepepow_transform_oracle_compiler}"
      -std=c11 -O2 -fno-fast-math -ffp-contract=off -frounding-math
      -fno-builtin -DHAVE_OPENLIBM=1
      "-DPEPEPOW_CORE_HOOHASH_C_PATH=\"${_pepepow_core_hoohash_source}\""
      "-I${PEPEPOW_CORE_SOURCE_DIR}/src"
      "-I${PEPEPOW_OPENLIBM_SOURCE_DIR}/include"
      "${CMAKE_CURRENT_SOURCE_DIR}/hoohash_transform_core_oracle.c"
      "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3.c"
      "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_dispatch.c"
      "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_portable.c"
      "${PEPEPOW_OPENLIBM_LIBRARY}"
      -lm -o "${_pepepow_transform_oracle}"
    BYPRODUCTS "${_pepepow_transform_oracle}"
    DEPENDS
      hoohash_transform_core_oracle.c
      "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/hoohash/hoohash.c"
      "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3.c"
      "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_dispatch.c"
      "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_portable.c"
      "${PEPEPOW_OPENLIBM_LIBRARY}"
    VERBATIM)
  add_dependencies(pepepow-hoohash-transform-core-oracle-build
    pepepow-hoohash-blake3-cpu-oracle
    pepepow-hoohash-matrix-core-oracle)

  add_executable(pepepow-hoohash-transform-core-oracle IMPORTED GLOBAL)
  set_target_properties(pepepow-hoohash-transform-core-oracle PROPERTIES
    IMPORTED_LOCATION "${_pepepow_transform_oracle}")

  if(PEPEPOW_CUDA_FULL_DIGEST_TESTS)
    set(_pepepow_digest_oracle
      "${CMAKE_CURRENT_BINARY_DIR}/pepepow-hoohash-digest-core-oracle${CMAKE_EXECUTABLE_SUFFIX}")
    add_custom_target(pepepow-hoohash-digest-core-oracle-build ALL
      COMMAND "${CMAKE_COMMAND}" -E env
        "PATH=${_pepepow_transform_compiler_dir}"
        "${_pepepow_transform_oracle_compiler}"
        -std=c11 -O2 -fno-fast-math -ffp-contract=off -frounding-math
        -fno-builtin -DHAVE_OPENLIBM=1
        "-DPEPEPOW_CORE_HOOHASH_C_PATH=\"${_pepepow_core_hoohash_source}\""
        "-I${PEPEPOW_CORE_SOURCE_DIR}/src"
        "-I${PEPEPOW_OPENLIBM_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/hoohash_digest_core_oracle.c"
        "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3.c"
        "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_dispatch.c"
        "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_portable.c"
        "${PEPEPOW_OPENLIBM_LIBRARY}"
        -lm -o "${_pepepow_digest_oracle}"
      BYPRODUCTS "${_pepepow_digest_oracle}"
      DEPENDS
        hoohash_digest_core_oracle.c
        "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/hoohash/hoohash.c"
        "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3.c"
        "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_dispatch.c"
        "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto/blake3_portable.c"
        "${PEPEPOW_OPENLIBM_LIBRARY}"
      VERBATIM)
    add_dependencies(pepepow-hoohash-digest-core-oracle-build
      pepepow-hoohash-transform-core-oracle-build)

    add_executable(pepepow-hoohash-digest-core-oracle IMPORTED GLOBAL)
    set_target_properties(pepepow-hoohash-digest-core-oracle PROPERTIES
      IMPORTED_LOCATION "${_pepepow_digest_oracle}")

    if(PEPEPOW_CUDA_BOUNDED_SEARCH_TESTS)
      find_package(Git REQUIRED)
      get_filename_component(_pepepow_miner_source_root
        "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
      execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${_pepepow_miner_source_root}"
          rev-parse --verify HEAD
        RESULT_VARIABLE _pepepow_miner_revision_status
        OUTPUT_VARIABLE _pepepow_miner_revision
        ERROR_VARIABLE _pepepow_miner_revision_error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
      if(NOT _pepepow_miner_revision_status EQUAL 0 OR
         NOT _pepepow_miner_revision MATCHES "^[0-9a-fA-F]+$")
        message(FATAL_ERROR
          "Could not identify the miner source revision for the CUDA cache identity: ${_pepepow_miner_revision_error}")
      endif()
      set(_pepepow_cuda_build_id
        "${_pepepow_miner_revision}-cuda${PEPEPOW_CUDA_TOOLKIT_RELEASE}-sm${PEPEPOW_CUDA_TEST_ARCHITECTURE}")

      add_executable(pepepow-cuda-slow-oracle-proxy
        ../../tests/cuda_slow_oracle_proxy.cpp)
      target_compile_features(pepepow-cuda-slow-oracle-proxy PRIVATE cxx_std_17)

      add_executable(pepepow-cuda-hoohash-search
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-search)
      target_include_directories(pepepow-cuda-hoohash-search PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
      target_compile_definitions(pepepow-cuda-hoohash-search PRIVATE
        PEPEPOW_CUDA_BOUNDED_SEARCH_ENGINE=1
        "PEPEPOW_CUDA_BUILD_ID=\"${_pepepow_cuda_build_id}\"")
      if(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
        target_compile_definitions(pepepow-cuda-hoohash-search PRIVATE
          PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS=1)
      endif()
      target_compile_options(pepepow-cuda-hoohash-search PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-search PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-search
        pepepow-hoohash-digest-core-oracle-build)

      add_test(NAME cuda_hoohash_bounded_search_core_recheck
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_bounded_search.py"
                --engine "$<TARGET_FILE:pepepow-cuda-hoohash-search>"
                --oracle "${_pepepow_digest_oracle}"
                --cpu-oracle "${_pepepow_digest_oracle}"
                --slow-oracle-proxy "$<TARGET_FILE:pepepow-cuda-slow-oracle-proxy>"
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-bounded-search-evidence")
      set_tests_properties(cuda_hoohash_bounded_search_core_recheck
        PROPERTIES
          TIMEOUT 180
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")

      add_test(NAME cuda_hoohash_persistent_search_cache_contract
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_persistent_search.py"
                --engine "$<TARGET_FILE:pepepow-cuda-hoohash-search>"
                --oracle "${_pepepow_digest_oracle}"
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-persistent-search-evidence")
      set_tests_properties(cuda_hoohash_persistent_search_cache_contract
        PROPERTIES
          TIMEOUT 180
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")

      if(PEPEPOW_CUDA_RESOURCE_FAILURE_TESTS)
        add_test(NAME cuda_hoohash_persistent_resource_init_failure_cleanup
          COMMAND "${Python3_EXECUTABLE}"
                  "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_resource_init_failure.py"
                  --engine "$<TARGET_FILE:pepepow-cuda-hoohash-search>"
                  --oracle "${_pepepow_digest_oracle}")
        set_tests_properties(cuda_hoohash_persistent_resource_init_failure_cleanup
          PROPERTIES
            TIMEOUT 120
            ENVIRONMENT_MODIFICATION
              "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
      endif()
    endif()

    add_executable(pepepow-cuda-hoohash-digest-stage
      cuda_hoohash_digest_stage.cu)
    configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage)
    target_compile_options(pepepow-cuda-hoohash-digest-stage PRIVATE
      "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
      "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
      "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
      "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
    set_target_properties(pepepow-cuda-hoohash-digest-stage PROPERTIES
      CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")

    add_test(NAME hoohash_cuda_full_digest_pinned_core_parity
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
              --oracle "${_pepepow_digest_oracle}"
              --device-stage "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage>"
              --evidence-dir
              "${CMAKE_CURRENT_BINARY_DIR}/cuda-full-digest-evidence")
    set_tests_properties(hoohash_cuda_full_digest_pinned_core_parity
      PROPERTIES
        TIMEOUT 360
        ENVIRONMENT_MODIFICATION
          "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")

    if(PEPEPOW_CUDA_FULL_DIGEST_10000_TESTS)
      add_test(NAME hoohash_cuda_full_digest_10000_nonce_parity
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
                --oracle "${_pepepow_digest_oracle}"
                --device-stage "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage>"
                --batch-start 0
                --batch-count 10000
                --batch-template-count 4
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-full-digest-10000-evidence")
      set_tests_properties(hoohash_cuda_full_digest_10000_nonce_parity
        PROPERTIES
          TIMEOUT 1800
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
    endif()

    if(PEPEPOW_CUDA_ZERO_VECTOR_SKIP_TESTS)
      add_executable(pepepow-cuda-hoohash-digest-stage-zero-skip
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-zero-skip)
      target_compile_definitions(
        pepepow-cuda-hoohash-digest-stage-zero-skip PRIVATE
        PEPEPOW_CUDA_ZERO_VECTOR_SKIP=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-zero-skip PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-zero-skip PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-zero-skip
        pepepow-hoohash-digest-core-oracle-build)

      add_test(NAME hoohash_cuda_zero_vector_skip_10000_nonce_parity
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
                --oracle "${_pepepow_digest_oracle}"
                --device-stage
                "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage-zero-skip>"
                --batch-start 0
                --batch-count 10000
                --batch-template-count 4
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-zero-vector-skip-10000-evidence")
      set_tests_properties(hoohash_cuda_zero_vector_skip_10000_nonce_parity
        PROPERTIES
          TIMEOUT 1800
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
    endif()

    if(PEPEPOW_CUDA_Q28_RNE_TESTS)
      add_executable(pepepow-cuda-hoohash-digest-stage-q28-rne
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-q28-rne)
      target_compile_definitions(pepepow-cuda-hoohash-digest-stage-q28-rne PRIVATE
        PEPEPOW_CUDA_Q28_RNE=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-q28-rne PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-q28-rne PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-q28-rne
        pepepow-hoohash-digest-core-oracle-build)

      add_test(NAME hoohash_cuda_q28_rne_10000_nonce_parity
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
                --oracle "${_pepepow_digest_oracle}"
                --device-stage
                "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage-q28-rne>"
                --batch-start 0
                --batch-count 10000
                --batch-template-count 4
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-q28-rne-10000-evidence")
      set_tests_properties(hoohash_cuda_q28_rne_10000_nonce_parity
        PROPERTIES
          TIMEOUT 1800
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
    endif()

    if(PEPEPOW_CUDA_Q28_ZERO_SKIP_TESTS)
      add_executable(pepepow-cuda-hoohash-digest-stage-q28-zero-skip
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-q28-zero-skip)
      target_compile_definitions(pepepow-cuda-hoohash-digest-stage-q28-zero-skip PRIVATE
        PEPEPOW_CUDA_Q28_RNE=1
        PEPEPOW_CUDA_ZERO_VECTOR_SKIP=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-q28-zero-skip PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-q28-zero-skip PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-q28-zero-skip
        pepepow-hoohash-digest-core-oracle-build)

      add_test(NAME hoohash_cuda_q28_zero_skip_10000_nonce_parity
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
                --oracle "${_pepepow_digest_oracle}"
                --device-stage
                "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage-q28-zero-skip>"
                --batch-start 0
                --batch-count 10000
                --batch-template-count 4
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-q28-zero-skip-10000-evidence")
      set_tests_properties(hoohash_cuda_q28_zero_skip_10000_nonce_parity
        PROPERTIES
          TIMEOUT 1800
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
    endif()

    if(PEPEPOW_CUDA_Q22_MOD32_ENGINE)
      add_executable(pepepow-cuda-hoohash-digest-stage-q22-mod32
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-q22-mod32)
      target_compile_definitions(pepepow-cuda-hoohash-digest-stage-q22-mod32 PRIVATE
        PEPEPOW_CUDA_Q22_MOD32_RNE=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-q22-mod32 PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-q22-mod32 PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-q22-mod32
        pepepow-hoohash-digest-core-oracle-build)
    endif()

    if(PEPEPOW_CUDA_Q24_RNE_ENGINE)
      add_executable(pepepow-cuda-hoohash-digest-stage-q24-rne
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-q24-rne)
      target_compile_definitions(pepepow-cuda-hoohash-digest-stage-q24-rne PRIVATE
        PEPEPOW_CUDA_Q24_RNE=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-q24-rne PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-q24-rne PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-q24-rne
        pepepow-hoohash-digest-core-oracle-build)
    endif()

    if(PEPEPOW_CUDA_ADAPTIVE_Q22_Q28_TESTS)
      add_executable(pepepow-cuda-hoohash-digest-stage-adaptive-q22-q28
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-adaptive-q22-q28)
      target_compile_definitions(pepepow-cuda-hoohash-digest-stage-adaptive-q22-q28 PRIVATE
        PEPEPOW_CUDA_ADAPTIVE_Q22_Q28=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-adaptive-q22-q28 PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-adaptive-q22-q28 PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-adaptive-q22-q28
        pepepow-hoohash-digest-core-oracle-build)

      add_test(NAME hoohash_cuda_adaptive_q22_q28_10000_nonce_parity
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
                --oracle "${_pepepow_digest_oracle}"
                --device-stage
                "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage-adaptive-q22-q28>"
                --batch-start 0
                --batch-count 10000
                --batch-template-count 4
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-adaptive-q22-q28-10000-evidence")
      set_tests_properties(hoohash_cuda_adaptive_q22_q28_10000_nonce_parity
        PROPERTIES
          TIMEOUT 1800
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
    endif()

    if(PEPEPOW_CUDA_FP64_SIMPLE_LUT_TESTS)
      add_executable(pepepow-cuda-hoohash-digest-stage-fp64-simple-lut
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-fp64-simple-lut)
      target_compile_definitions(pepepow-cuda-hoohash-digest-stage-fp64-simple-lut PRIVATE
        PEPEPOW_CUDA_FP64_SIMPLE_LUT=1
        PEPEPOW_CUDA_ZERO_VECTOR_SKIP=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-fp64-simple-lut PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-fp64-simple-lut PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-fp64-simple-lut
        pepepow-hoohash-digest-core-oracle-build)

      add_test(NAME hoohash_cuda_fp64_simple_lut_10000_nonce_parity
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
                --oracle "${_pepepow_digest_oracle}"
                --device-stage
                "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage-fp64-simple-lut>"
                --batch-start 0
                --batch-count 10000
                --batch-template-count 4
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-fp64-simple-lut-10000-evidence")
      set_tests_properties(hoohash_cuda_fp64_simple_lut_10000_nonce_parity
        PROPERTIES
          TIMEOUT 1800
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
    endif()

    if(PEPEPOW_CUDA_BLAKE3_MIDSTATE_TESTS)
      add_executable(pepepow-cuda-hoohash-digest-stage-blake3-midstate
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-blake3-midstate)
      target_compile_definitions(pepepow-cuda-hoohash-digest-stage-blake3-midstate PRIVATE
        PEPEPOW_CUDA_BLAKE3_MIDSTATE=1
        PEPEPOW_CUDA_FP64_SIMPLE_LUT=1
        PEPEPOW_CUDA_ZERO_VECTOR_SKIP=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-blake3-midstate PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-blake3-midstate PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-blake3-midstate
        pepepow-hoohash-digest-core-oracle-build)

      add_test(NAME hoohash_cuda_blake3_midstate_10000_nonce_parity
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
                --oracle "${_pepepow_digest_oracle}"
                --device-stage
                "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage-blake3-midstate>"
                --batch-start 0
                --batch-count 10000
                --batch-template-count 4
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-blake3-midstate-10000-evidence")
      set_tests_properties(hoohash_cuda_blake3_midstate_10000_nonce_parity
        PROPERTIES
          TIMEOUT 1800
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
    endif()

    if(PEPEPOW_CUDA_INTEGER_SELECTOR_TESTS)
      add_executable(pepepow-cuda-hoohash-digest-stage-integer-selector
        cuda_hoohash_digest_stage.cu)
      configure_cuda_probe_target(pepepow-cuda-hoohash-digest-stage-integer-selector)
      target_compile_definitions(pepepow-cuda-hoohash-digest-stage-integer-selector PRIVATE
        PEPEPOW_CUDA_INTEGER_SELECTOR=1
        PEPEPOW_CUDA_FP64_SIMPLE_LUT=1
        PEPEPOW_CUDA_ZERO_VECTOR_SKIP=1)
      target_compile_options(pepepow-cuda-hoohash-digest-stage-integer-selector PRIVATE
        "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
        "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
      set_target_properties(pepepow-cuda-hoohash-digest-stage-integer-selector PROPERTIES
        CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")
      add_dependencies(pepepow-cuda-hoohash-digest-stage-integer-selector
        pepepow-hoohash-digest-core-oracle-build)

      add_test(NAME hoohash_cuda_integer_selector_10000_nonce_parity
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_digest.py"
                --oracle "${_pepepow_digest_oracle}"
                --device-stage
                "$<TARGET_FILE:pepepow-cuda-hoohash-digest-stage-integer-selector>"
                --batch-start 0
                --batch-count 10000
                --batch-template-count 4
                --evidence-dir
                "${CMAKE_CURRENT_BINARY_DIR}/cuda-integer-selector-10000-evidence")
      set_tests_properties(hoohash_cuda_integer_selector_10000_nonce_parity
        PROPERTIES
          TIMEOUT 1800
          ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
    endif()
  endif()

  add_executable(pepepow-cuda-hoohash-transform-stage
    cuda_hoohash_transform_stage.cu)
  configure_cuda_probe_target(pepepow-cuda-hoohash-transform-stage)
  target_compile_options(pepepow-cuda-hoohash-transform-stage PRIVATE
    "$<$<COMPILE_LANGUAGE:CUDA>:--fmad=false>"
    "$<$<COMPILE_LANGUAGE:CUDA>:--ftz=false>"
    "$<$<COMPILE_LANGUAGE:CUDA>:--prec-div=true>"
    "$<$<COMPILE_LANGUAGE:CUDA>:--prec-sqrt=true>")
  set_target_properties(pepepow-cuda-hoohash-transform-stage PROPERTIES
    CUDA_ARCHITECTURES "${PEPEPOW_CUDA_TEST_ARCHITECTURE}")

  add_test(NAME hoohash_cuda_fp64_transform_diagnostics
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_hoohash_transforms.py"
            --core-oracle "$<TARGET_FILE:pepepow-hoohash-transform-core-oracle>"
            --matrix-oracle "$<TARGET_FILE:pepepow-hoohash-matrix-core-oracle>"
            --blake3-oracle "$<TARGET_FILE:pepepow-hoohash-blake3-cpu-oracle>"
            --device-stage "$<TARGET_FILE:pepepow-cuda-hoohash-transform-stage>"
            --architecture "${PEPEPOW_CUDA_TEST_ARCHITECTURE}"
            --oracle-compiler "${_pepepow_transform_oracle_compiler}"
            --openlibm-library "${PEPEPOW_OPENLIBM_LIBRARY}"
            --report "${CMAKE_CURRENT_BINARY_DIR}/cuda-transform-diagnostic-report.json"
            --evidence-dir "${CMAKE_CURRENT_BINARY_DIR}/cuda-transform-evidence")
  set_tests_properties(hoohash_cuda_fp64_transform_diagnostics
    PROPERTIES
      TIMEOUT 180
      ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${_pepepow_transform_compiler_dir};PATH=path_list_prepend:${CUDAToolkit_BIN_DIR}")
endif()

if(BUILD_TESTING)
  # This separate test-only binary emits deterministic error fixtures before
  # touching CUDA. It never impersonates the real device probe executable.
  add_executable(cuda-device-probe-error-fixtures cuda_device_probe.cu)
  target_compile_definitions(cuda-device-probe-error-fixtures PRIVATE
    PEPEPOW_CUDA_DEVICE_PROBE_TEST_FIXTURES=1)
  configure_cuda_probe_target(cuda-device-probe-error-fixtures)

  add_test(NAME cuda_device_probe_json_contract
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_device_probe.py"
            --probe "$<TARGET_FILE:pepepow-cuda-device-probe>"
            --fixtures "$<TARGET_FILE:cuda-device-probe-error-fixtures>")
  set_tests_properties(cuda_device_probe_json_contract PROPERTIES TIMEOUT 15)

  add_test(NAME cuda_device_execution_skip_policy
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../tests/test_cuda_device_execution_policy.py")
  set_tests_properties(cuda_device_execution_skip_policy PROPERTIES TIMEOUT 5)
endif()
