cmake_minimum_required(VERSION 3.20)
project(pepepow_kat C)
include(CTest)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(HARNESS_CONTRACT_TESTS_ONLY "Build synthetic harness contract test (NOT HooHash)" OFF)
option(PEPEPOW_NATIVE_STRATUM_SEARCH "Build the offline Stratum replay with pinned Core search" OFF)
option(PEPEPOW_ENABLE_LIVE_POOL_MINER "Build the explicitly opt-in public Stratum CPU miner" OFF)
option(PEPEPOW_ENABLE_DESKTOP_ALPHA "Build the opt-in Qt Desktop Alpha" OFF)
option(PEPEPOW_ENABLE_PROCESS_TEST_HOOKS
  "Enable Windows process-containment fault injection for native tests" OFF)
option(PEPEPOW_SESSION_WAIT_RESEARCH "Build the loopback-only completion-wait research miner" OFF)
option(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH "Build the Windows loopback socket-event research miner" OFF)
option(PEPEPOW_STAGE9_BATCH_RESEARCH "Build the Windows loopback fixed-batch research miner" OFF)
option(PEPEPOW_WATCHER_LIFECYCLE_RESEARCH "Build the CPU-only watcher lifecycle experiment" OFF)
option(PEPEPOW_WATCHER_PAIR_RESEARCH "Build loopback-only watcher comparison miners" OFF)
set(PEPEPOW_REFERENCE_LIBRARY "" CACHE FILEPATH "Reviewed library exporting hoohashv110")
set(PEPEPOW_CORE_SOURCE_DIR "" CACHE PATH "Pinned external PePe-core checkout root (not vendored)")
set(PEPEPOW_CORE_EXPECTED_SHA "" CACHE STRING "Full 40-hex reviewed Core commit SHA (required with source checkout)")

if(PEPEPOW_ENABLE_DESKTOP_ALPHA)
  enable_language(CXX)
endif()

if(PEPEPOW_NATIVE_STRATUM_SEARCH AND (HARNESS_CONTRACT_TESTS_ONLY OR NOT PEPEPOW_CORE_SOURCE_DIR))
  message(FATAL_ERROR "Native Stratum replay requires the pinned Core source build")
endif()

if(PEPEPOW_ENABLE_DESKTOP_ALPHA)
  add_subdirectory(gui)
endif()
if(PEPEPOW_ENABLE_LIVE_POOL_MINER AND NOT PEPEPOW_NATIVE_STRATUM_SEARCH)
  message(FATAL_ERROR "The live Pool CPU miner requires the pinned Core native Stratum build")
endif()
if(PEPEPOW_SESSION_WAIT_RESEARCH AND NOT PEPEPOW_ENABLE_LIVE_POOL_MINER)
  message(FATAL_ERROR "Session wait research requires the native live miner build")
endif()
if(PEPEPOW_WATCHER_PAIR_RESEARCH AND NOT PEPEPOW_ENABLE_LIVE_POOL_MINER)
  message(FATAL_ERROR "Watcher pair research requires the native live miner build")
endif()
if(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH AND (NOT WIN32 OR NOT PEPEPOW_ENABLE_LIVE_POOL_MINER))
  message(FATAL_ERROR "Socket event research requires Windows and the native live miner build")
endif()
if(PEPEPOW_STAGE9_BATCH_RESEARCH AND (NOT WIN32 OR NOT PEPEPOW_ENABLE_LIVE_POOL_MINER))
  message(FATAL_ERROR "Stage 9 batch research requires Windows and the native live miner build")
endif()

if(HARNESS_CONTRACT_TESTS_ONLY)
  if(PEPEPOW_REFERENCE_LIBRARY OR PEPEPOW_CORE_SOURCE_DIR OR PEPEPOW_CORE_EXPECTED_SHA)
    message(FATAL_ERROR "Synthetic contract mode must not mix with a real reference")
  endif()
  add_executable(kat-contract-test tools/kat.c tests/harness/synthetic_reference.c)
else()
  if(PEPEPOW_REFERENCE_LIBRARY AND PEPEPOW_CORE_SOURCE_DIR)
    message(FATAL_ERROR "Choose exactly one reference source: library OR Core checkout")
  elseif(PEPEPOW_CORE_SOURCE_DIR)
    string(LENGTH "${PEPEPOW_CORE_EXPECTED_SHA}" core_sha_length)
    if(NOT PEPEPOW_CORE_EXPECTED_SHA MATCHES "^[0-9a-fA-F]+$" OR NOT core_sha_length EQUAL 40)
      message(FATAL_ERROR "PEPEPOW_CORE_EXPECTED_SHA must be a full 40-character hex commit SHA")
    endif()
    find_package(Git REQUIRED)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${PEPEPOW_CORE_SOURCE_DIR}" rev-parse --verify HEAD
      RESULT_VARIABLE core_git_status OUTPUT_VARIABLE core_actual_sha ERROR_QUIET
      OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT core_git_status EQUAL 0 OR NOT core_actual_sha STREQUAL PEPEPOW_CORE_EXPECTED_SHA)
      message(FATAL_ERROR "Core checkout HEAD does not match PEPEPOW_CORE_EXPECTED_SHA (actual: ${core_actual_sha})")
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${PEPEPOW_CORE_SOURCE_DIR}" status --porcelain --untracked-files=no
      RESULT_VARIABLE core_status_result OUTPUT_VARIABLE core_dirty OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT core_status_result EQUAL 0 OR NOT core_dirty STREQUAL "")
      message(FATAL_ERROR "Core checkout contains tracked modifications; use a clean pinned checkout")
    endif()
    set(CORE_CRYPTO "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto")
    foreach(source IN ITEMS hoohash/hoohash.c blake3.c blake3_dispatch.c blake3_portable.c)
      if(NOT EXISTS "${CORE_CRYPTO}/${source}")
        message(FATAL_ERROR "Missing pinned Core source: ${CORE_CRYPTO}/${source}")
      endif()
    endforeach()
    # Do not silently use platform libm: Core consensus requires reviewed FP64 semantics.
    find_path(OPENLIBM_INCLUDE_DIR NAMES openlibm_math.h REQUIRED)
    find_library(OPENLIBM_LIBRARY NAMES openlibm REQUIRED)
    add_library(pepepow_core_reference STATIC
      "${CORE_CRYPTO}/hoohash/hoohash.c"
      "${CORE_CRYPTO}/blake3.c"
      "${CORE_CRYPTO}/blake3_dispatch.c"
      "${CORE_CRYPTO}/blake3_portable.c")
    target_include_directories(pepepow_core_reference PRIVATE
      "${CORE_CRYPTO}" "${OPENLIBM_INCLUDE_DIR}")
    target_compile_definitions(pepepow_core_reference PRIVATE HAVE_OPENLIBM=1)
    if(MSVC)
      target_compile_options(pepepow_core_reference PRIVATE /fp:strict)
    elseif(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
      target_compile_options(pepepow_core_reference PRIVATE -fno-fast-math -ffp-contract=off)
    endif()
    target_link_libraries(pepepow_core_reference PUBLIC "${OPENLIBM_LIBRARY}")
    set(PEPEPOW_REFERENCE_LIBRARY pepepow_core_reference)
  elseif(NOT PEPEPOW_REFERENCE_LIBRARY OR NOT EXISTS "${PEPEPOW_REFERENCE_LIBRARY}")
    message(FATAL_ERROR "Supply a reviewed PEPEPOW_REFERENCE_LIBRARY or PEPEPOW_CORE_SOURCE_DIR; no synthetic fallback")
  endif()
  add_executable(pepepow-kat tools/kat.c)
  target_link_libraries(pepepow-kat PRIVATE "${PEPEPOW_REFERENCE_LIBRARY}")
  enable_language(CXX)
  add_executable(pepepow-offline-search tools/offline_cpu_search.cpp)
  target_compile_features(pepepow-offline-search PRIVATE cxx_std_17)
  target_include_directories(pepepow-offline-search PRIVATE include)
  target_link_libraries(pepepow-offline-search PRIVATE "${PEPEPOW_REFERENCE_LIBRARY}")

  find_package(Threads REQUIRED)
  add_executable(pepepow-cpu-benchmark tools/cpu_benchmark_main.cpp tools/cpu_benchmark.cpp)
  target_compile_features(pepepow-cpu-benchmark PRIVATE cxx_std_20)
  target_include_directories(pepepow-cpu-benchmark PRIVATE include)
  target_link_libraries(pepepow-cpu-benchmark PRIVATE "${PEPEPOW_REFERENCE_LIBRARY}" Threads::Threads)
  if(WIN32)
    target_link_libraries(pepepow-cpu-benchmark PRIVATE psapi)
  endif()

  if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    if(PEPEPOW_WATCHER_LIFECYCLE_RESEARCH)
      add_subdirectory(tools/research/watcher_lifecycle)
    endif()
    add_test(NAME stage9_acceptance_contract
      COMMAND "${Python3_EXECUTABLE}" -B
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stage9_acceptance_contract.py")
    set_tests_properties(stage9_acceptance_contract PROPERTIES TIMEOUT 15)
    if(PEPEPOW_STAGE9_BATCH_RESEARCH)
      add_test(NAME stage9_batch_cli_isolation
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stage9_batch_cli.py"
          "$<TARGET_FILE:pepepow-live-miner>" "$<TARGET_FILE:pepepow-stage9-batch-research-miner>")
      set_tests_properties(stage9_batch_cli_isolation PROPERTIES TIMEOUT 30)
    endif()
    add_test(NAME host_batch_plan_model
      COMMAND "${Python3_EXECUTABLE}" -B -m unittest discover
        -s "${CMAKE_CURRENT_SOURCE_DIR}/tests" -p test_host_batch_plan.py)
    set_tests_properties(host_batch_plan_model PROPERTIES TIMEOUT 15)
    add_test(NAME host_overlap_plan_model
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_host_overlap_plan.py")
    set_tests_properties(host_overlap_plan_model PROPERTIES TIMEOUT 15)
    if(PEPEPOW_ENABLE_LIVE_POOL_MINER)
      if(WIN32)
        add_test(NAME stage10_batch_cli_policy
          COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stage10_batch_cli.py"
            "$<TARGET_FILE:pepepow-live-miner>")
        set_tests_properties(stage10_batch_cli_policy PROPERTIES TIMEOUT 40)
      endif()
      if(WIN32)
        add_executable(pepepow-socket-wait-fault-test-miner
          tools/offline_stratum_miner.cpp tools/cpu_benchmark.cpp)
        target_compile_features(pepepow-socket-wait-fault-test-miner PRIVATE cxx_std_20)
        target_compile_definitions(pepepow-socket-wait-fault-test-miner PRIVATE
          PEPEPOW_ENABLE_LIVE_POOL_MINER=1 PEPEPOW_SOCKET_WAIT_TEST_HOOKS=1)
        target_include_directories(pepepow-socket-wait-fault-test-miner PRIVATE include)
        target_link_libraries(pepepow-socket-wait-fault-test-miner PRIVATE
          pepepow_core_reference OpenSSL::Crypto Threads::Threads ws2_32 psapi)
        if(MSVC)
          target_compile_options(pepepow-socket-wait-fault-test-miner PRIVATE /W4 /WX)
        else()
          target_compile_options(pepepow-socket-wait-fault-test-miner PRIVATE -Wall -Wextra -Werror -pedantic)
        endif()
        set(socket_wait_fault_binary "$<TARGET_FILE:pepepow-socket-wait-fault-test-miner>")
      else()
        set(socket_wait_fault_binary "none")
      endif()
      add_test(NAME socket_wait_optin_loopback
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_socket_wait_optin.py"
          "$<TARGET_FILE:pepepow-live-cpu-miner>" "${socket_wait_fault_binary}"
          "${CMAKE_CURRENT_BINARY_DIR}")
      set_tests_properties(socket_wait_optin_loopback PROPERTIES TIMEOUT 90)
    endif()
    add_executable(test_cpu_worker_pool tests/test_cpu_worker_pool.cpp)
    target_compile_features(test_cpu_worker_pool PRIVATE cxx_std_20)
    target_include_directories(test_cpu_worker_pool PRIVATE include)
    target_link_libraries(test_cpu_worker_pool PRIVATE "${PEPEPOW_REFERENCE_LIBRARY}" Threads::Threads)
    add_test(NAME cpu_worker_pool COMMAND test_cpu_worker_pool)
    set_tests_properties(cpu_worker_pool PROPERTIES TIMEOUT 30)
    add_executable(test_cpu_benchmark_accounting tests/test_cpu_benchmark_accounting.cpp)
    target_compile_features(test_cpu_benchmark_accounting PRIVATE cxx_std_20)
    target_include_directories(test_cpu_benchmark_accounting PRIVATE tools)
    add_test(NAME cpu_benchmark_accounting COMMAND test_cpu_benchmark_accounting)
    set_tests_properties(cpu_benchmark_accounting PROPERTIES TIMEOUT 5)
    add_test(NAME cpu_benchmark_cli
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cpu_benchmark_cli.py"
              "$<TARGET_FILE:pepepow-cpu-benchmark>")
    set_tests_properties(cpu_benchmark_cli PROPERTIES TIMEOUT 15)
  endif()
endif()

if(PEPEPOW_NATIVE_STRATUM_SEARCH)
  find_package(OpenSSL REQUIRED COMPONENTS Crypto)
  find_package(Threads REQUIRED)
  add_executable(offline_stratum_replay tools/offline_stratum_replay.cpp)
  target_compile_features(offline_stratum_replay PRIVATE cxx_std_20)
  target_compile_definitions(offline_stratum_replay PRIVATE PEPEPOW_NATIVE_STRATUM_SEARCH)
  target_include_directories(offline_stratum_replay PRIVATE include)
  target_link_libraries(offline_stratum_replay PRIVATE pepepow_core_reference OpenSSL::Crypto)

  add_executable(offline_stratum_miner tools/offline_stratum_miner.cpp tools/cpu_benchmark.cpp)
  target_compile_features(offline_stratum_miner PRIVATE cxx_std_20)
  target_include_directories(offline_stratum_miner PRIVATE include)
  target_link_libraries(offline_stratum_miner PRIVATE
    pepepow_core_reference OpenSSL::Crypto Threads::Threads)
  if(WIN32)
    target_link_libraries(offline_stratum_miner PRIVATE ws2_32 psapi)
  endif()
  if(MSVC)
    target_compile_options(offline_stratum_miner PRIVATE /W4 /WX)
  else()
    target_compile_options(offline_stratum_miner PRIVATE -Wall -Wextra -Werror -pedantic)
  endif()

  if(PEPEPOW_ENABLE_LIVE_POOL_MINER)
    add_executable(pepepow-live-cpu-miner tools/offline_stratum_miner.cpp tools/cpu_benchmark.cpp)
    target_compile_features(pepepow-live-cpu-miner PRIVATE cxx_std_20)
    target_compile_definitions(pepepow-live-cpu-miner PRIVATE PEPEPOW_ENABLE_LIVE_POOL_MINER=1)
    target_include_directories(pepepow-live-cpu-miner PRIVATE include)
    target_link_libraries(pepepow-live-cpu-miner PRIVATE
      pepepow_core_reference OpenSSL::Crypto Threads::Threads)
    if(WIN32)
      target_link_libraries(pepepow-live-cpu-miner PRIVATE ws2_32 psapi)
    endif()
    if(MSVC)
      target_compile_options(pepepow-live-cpu-miner PRIVATE /W4 /WX)
    else()
      target_compile_options(pepepow-live-cpu-miner PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()

    add_executable(pepepow-live-miner
      tools/offline_stratum_miner.cpp tools/cpu_benchmark.cpp
      src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
    target_compile_features(pepepow-live-miner PRIVATE cxx_std_20)
    target_compile_definitions(pepepow-live-miner PRIVATE
      PEPEPOW_ENABLE_LIVE_POOL_MINER=1 PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH=1)
    target_include_directories(pepepow-live-miner PRIVATE include)
    target_link_libraries(pepepow-live-miner PRIVATE
      pepepow_core_reference OpenSSL::Crypto Threads::Threads)
    if(WIN32)
      target_link_libraries(pepepow-live-miner PRIVATE ws2_32 psapi)
    endif()
    if(MSVC)
      target_compile_options(pepepow-live-miner PRIVATE /W4 /WX)
    else()
      target_compile_options(pepepow-live-miner PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()

    if(PEPEPOW_WATCHER_PAIR_RESEARCH)
      foreach(variant IN ITEMS control candidate)
        set(target pepepow-watcher-${variant}-miner)
        add_executable(${target}
          tools/offline_stratum_miner.cpp tools/cpu_benchmark.cpp
          src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
        target_compile_features(${target} PRIVATE cxx_std_20)
        target_compile_definitions(${target} PRIVATE
          PEPEPOW_ENABLE_LIVE_POOL_MINER=1 PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH=1
          PEPEPOW_WATCHER_PAIR_RESEARCH=1)
        if(variant STREQUAL "candidate")
          target_compile_definitions(${target} PRIVATE PEPEPOW_RESEARCH_STOP_AWARE_WATCH=1)
        endif()
        target_include_directories(${target} PRIVATE include)
        target_link_libraries(${target} PRIVATE
          pepepow_core_reference OpenSSL::Crypto Threads::Threads)
        if(WIN32)
          target_link_libraries(${target} PRIVATE ws2_32 psapi)
        endif()
        if(MSVC)
          target_compile_options(${target} PRIVATE /W4 /WX)
        else()
          target_compile_options(${target} PRIVATE -Wall -Wextra -Werror -pedantic)
        endif()
      endforeach()
    endif()

    if(PEPEPOW_SESSION_WAIT_RESEARCH)
      add_executable(pepepow-session-wait-research-miner
        tools/offline_stratum_miner.cpp tools/cpu_benchmark.cpp
        src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
      target_compile_features(pepepow-session-wait-research-miner PRIVATE cxx_std_20)
      target_compile_definitions(pepepow-session-wait-research-miner PRIVATE
        PEPEPOW_ENABLE_LIVE_POOL_MINER=1 PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH=1
        PEPEPOW_SESSION_WAIT_RESEARCH=1)
      target_include_directories(pepepow-session-wait-research-miner PRIVATE include)
      target_link_libraries(pepepow-session-wait-research-miner PRIVATE
        pepepow_core_reference OpenSSL::Crypto Threads::Threads)
      if(WIN32)
        target_link_libraries(pepepow-session-wait-research-miner PRIVATE ws2_32 psapi)
      endif()
      if(MSVC)
        target_compile_options(pepepow-session-wait-research-miner PRIVATE /W4 /WX)
      else()
        target_compile_options(pepepow-session-wait-research-miner PRIVATE -Wall -Wextra -Werror -pedantic)
      endif()
    endif()

    if(PEPEPOW_STAGE9_BATCH_RESEARCH)
      add_executable(pepepow-stage9-batch-research-miner
        tools/offline_stratum_miner.cpp tools/cpu_benchmark.cpp
        src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
      target_compile_features(pepepow-stage9-batch-research-miner PRIVATE cxx_std_20)
      target_compile_definitions(pepepow-stage9-batch-research-miner PRIVATE
        PEPEPOW_ENABLE_LIVE_POOL_MINER=1 PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH=1
        PEPEPOW_STAGE9_BATCH_RESEARCH=1)
      target_include_directories(pepepow-stage9-batch-research-miner PRIVATE include)
      target_link_libraries(pepepow-stage9-batch-research-miner PRIVATE
        pepepow_core_reference OpenSSL::Crypto Threads::Threads ws2_32 psapi)
      if(MSVC)
        target_compile_options(pepepow-stage9-batch-research-miner PRIVATE /W4 /WX)
      else()
        target_compile_options(pepepow-stage9-batch-research-miner PRIVATE -Wall -Wextra -Werror -pedantic)
      endif()
    endif()

    if(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH)
      add_executable(pepepow-socket-event-research-miner
        tools/offline_stratum_miner.cpp tools/cpu_benchmark.cpp
        src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
      target_compile_features(pepepow-socket-event-research-miner PRIVATE cxx_std_20)
      target_compile_definitions(pepepow-socket-event-research-miner PRIVATE
        PEPEPOW_ENABLE_LIVE_POOL_MINER=1 PEPEPOW_ENABLE_CUDA_PROCESS_SEARCH=1
        PEPEPOW_SESSION_WAIT_RESEARCH=1 PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH=1)
      target_include_directories(pepepow-socket-event-research-miner PRIVATE include)
      target_link_libraries(pepepow-socket-event-research-miner PRIVATE
        pepepow_core_reference OpenSSL::Crypto Threads::Threads ws2_32 psapi)
      if(MSVC)
        target_compile_options(pepepow-socket-event-research-miner PRIVATE /W4 /WX)
      else()
        target_compile_options(pepepow-socket-event-research-miner PRIVATE -Wall -Wextra -Werror -pedantic)
      endif()
    endif()

    if(NOT WIN32)
      add_executable(pepepow-v014-ipc-child-guard tools/v014_ipc_child_guard.cpp)
      target_compile_features(pepepow-v014-ipc-child-guard PRIVATE cxx_std_20)
      target_include_directories(pepepow-v014-ipc-child-guard PRIVATE include)
      target_compile_options(pepepow-v014-ipc-child-guard PRIVATE
        -Wall -Wextra -Werror -pedantic)
    endif()
  endif()

  if(BUILD_TESTING)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    if(PEPEPOW_SESSION_SOCKET_EVENT_RESEARCH)
      add_test(NAME socket_event_research_cli_isolation
        COMMAND "${Python3_EXECUTABLE}" -B
          "${CMAKE_CURRENT_SOURCE_DIR}/tools/research/session_wait/test_socket_event_cli.py"
          "$<TARGET_FILE:pepepow-socket-event-research-miner>"
          "$<TARGET_FILE:pepepow-live-miner>")
      set_tests_properties(socket_event_research_cli_isolation PROPERTIES TIMEOUT 15)
    endif()
    add_executable(test_stage10_batch_fake_helper tests/fake_cuda_persistent_engine.cpp)
    target_compile_features(test_stage10_batch_fake_helper PRIVATE cxx_std_20)
    target_include_directories(test_stage10_batch_fake_helper PRIVATE include)
    add_executable(test_stage10_batch_adapter tests/test_cuda_batch_adapter_core.cpp
      src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
    target_compile_features(test_stage10_batch_adapter PRIVATE cxx_std_20)
    target_include_directories(test_stage10_batch_adapter PRIVATE include)
    target_link_libraries(test_stage10_batch_adapter PRIVATE pepepow_core_reference Threads::Threads)
    if(WIN32)
      set(stage10_guard "unused-on-windows")
    else()
      set(stage10_guard "$<TARGET_FILE:pepepow-v014-ipc-child-guard>")
    endif()
    if(PEPEPOW_WATCHER_PAIR_RESEARCH)
      add_test(NAME watcher_pair_cli_isolation
        COMMAND "${Python3_EXECUTABLE}" -B
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_watcher_pair_cli.py"
          "$<TARGET_FILE:pepepow-watcher-control-miner>"
          "$<TARGET_FILE:pepepow-watcher-candidate-miner>"
          "$<TARGET_FILE:test_stage10_batch_fake_helper>" "${stage10_guard}")
      set_tests_properties(watcher_pair_cli_isolation PROPERTIES TIMEOUT 45)
      add_test(NAME watcher_pair_plan_contract
        COMMAND "${Python3_EXECUTABLE}" -B
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stage11_watcher_acceptance.py")
      set_tests_properties(watcher_pair_plan_contract PROPERTIES TIMEOUT 15)
    endif()
    add_test(NAME stage10_batch_adapter_core_kat
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stage10_adapter_core.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/g1-offline-search-fixed.json"
        "$<TARGET_FILE:test_stage10_batch_adapter>" "$<TARGET_FILE:test_stage10_batch_fake_helper>"
        "${stage10_guard}")
    set_tests_properties(stage10_batch_adapter_core_kat PROPERTIES TIMEOUT 120)
    add_executable(test_stage10_ipc_boundaries tests/test_cuda_engine_ipc_protocol.cpp)
    target_compile_features(test_stage10_ipc_boundaries PRIVATE cxx_std_20)
    target_include_directories(test_stage10_ipc_boundaries PRIVATE include)
    add_test(NAME stage10_ipc_boundaries COMMAND test_stage10_ipc_boundaries)
    set_tests_properties(stage10_ipc_boundaries PROPERTIES TIMEOUT 10)
    add_executable(test_stage10_adapter_lifecycle tests/test_cuda_persistent_search_engine.cpp
      src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
    target_compile_features(test_stage10_adapter_lifecycle PRIVATE cxx_std_20)
    target_include_directories(test_stage10_adapter_lifecycle PRIVATE include)
    target_link_libraries(test_stage10_adapter_lifecycle PRIVATE Threads::Threads)
    add_test(NAME stage10_adapter_lifecycle COMMAND test_stage10_adapter_lifecycle
      "$<TARGET_FILE:test_stage10_batch_fake_helper>" "${stage10_guard}")
    set_tests_properties(stage10_adapter_lifecycle PROPERTIES TIMEOUT 20)
    if(PEPEPOW_WATCHER_LIFECYCLE_RESEARCH)
      add_executable(test_stop_aware_adapter_lifecycle tests/test_cuda_persistent_search_engine.cpp
        src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
      target_compile_features(test_stop_aware_adapter_lifecycle PRIVATE cxx_std_20)
      target_compile_definitions(test_stop_aware_adapter_lifecycle PRIVATE PEPEPOW_RESEARCH_STOP_AWARE_WATCH=1)
      target_include_directories(test_stop_aware_adapter_lifecycle PRIVATE include)
      target_link_libraries(test_stop_aware_adapter_lifecycle PRIVATE Threads::Threads)
      add_test(NAME stop_aware_adapter_lifecycle COMMAND test_stop_aware_adapter_lifecycle
        "$<TARGET_FILE:test_stage10_batch_fake_helper>" "${stage10_guard}")
      set_tests_properties(stop_aware_adapter_lifecycle PROPERTIES TIMEOUT 30)
      add_executable(test_stop_aware_adapter_core tests/test_cuda_batch_adapter_core.cpp
        src/cuda_engine_ipc_process.cpp src/cuda_engine_ipc_session.cpp)
      target_compile_features(test_stop_aware_adapter_core PRIVATE cxx_std_20)
      target_compile_definitions(test_stop_aware_adapter_core PRIVATE PEPEPO_RESEARCH_STOP_AWARE_WATCH=1)
      target_include_directories(test_stop_aware_adapter_core PRIVATE include)
      target_link_libraries(test_stop_aware_adapter_core PRIVATE pepepow_core_reference Threads::Threads)
      add_test(NAME stop_aware_adapter_core_kat
        COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stage10_adapter_core.py"
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/g1-offline-search-fixed.json"
          "$<TARGET_FILE:test_stop_aware_adapter_core>" "$<TARGET_FILE:test_stage10_batch_fake_helper>"
          "${stage10_guard}")
      set_tests_properties(stop_aware_adapter_core_kat PROPERTIES TIMEOUT 120)
    endif()
    add_test(NAME stage10_timing_audit_contract
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stage10_timing_audit.py")
    set_tests_properties(stage10_timing_audit_contract PROPERTIES TIMEOUT 10)
    add_test(NAME stage11_host_residual_audit_contract
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_stage11_host_residual_audit.py")
    set_tests_properties(stage11_host_residual_audit_contract PROPERTIES TIMEOUT 10)
    add_test(NAME gpu_client_attribution_contract
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_gpu_client_attribution.py")
    set_tests_properties(gpu_client_attribution_contract PROPERTIES TIMEOUT 20)
    add_test(NAME gpu_client_policy_audit_contract
      COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_gpu_client_policy_audit.py")
    set_tests_properties(gpu_client_policy_audit_contract PROPERTIES TIMEOUT 20)
    add_executable(test_native_stratum_search tests/test_native_stratum_search.cpp)
    target_compile_features(test_native_stratum_search PRIVATE cxx_std_20)
    target_include_directories(test_native_stratum_search PRIVATE include)
    target_link_libraries(test_native_stratum_search PRIVATE
      pepepow_core_reference OpenSSL::Crypto Threads::Threads)
    add_test(NAME native_stratum_search COMMAND test_native_stratum_search)
    set_tests_properties(native_stratum_search PROPERTIES TIMEOUT 10)
    add_executable(test_stratum_share_target tests/test_stratum_share_target.cpp)
    target_compile_features(test_stratum_share_target PRIVATE cxx_std_20)
    target_include_directories(test_stratum_share_target PRIVATE include)
    if(MSVC)
      target_compile_options(test_stratum_share_target PRIVATE /W4 /WX)
    else()
      target_compile_options(test_stratum_share_target PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    add_test(NAME stratum_share_target_contract COMMAND test_stratum_share_target)
    set_tests_properties(stratum_share_target_contract PROPERTIES TIMEOUT 5)

    add_executable(test_cuda_search_result_decoder tests/test_cuda_search_result_decoder.cpp)
    target_compile_features(test_cuda_search_result_decoder PRIVATE cxx_std_20)
    target_include_directories(test_cuda_search_result_decoder PRIVATE include)
    add_test(NAME cuda_search_result_decoder COMMAND test_cuda_search_result_decoder)
    set_tests_properties(cuda_search_result_decoder PROPERTIES TIMEOUT 5)

    add_executable(test_cuda_search_process tests/test_cuda_search_process.cpp)
    target_compile_features(test_cuda_search_process PRIVATE cxx_std_20)
    target_include_directories(test_cuda_search_process PRIVATE include)
    target_link_libraries(test_cuda_search_process PRIVATE
      pepepow_core_reference Threads::Threads)
    if(MSVC)
      target_compile_options(test_cuda_search_process PRIVATE /W4 /WX)
    else()
      target_compile_options(test_cuda_search_process PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    add_test(NAME cuda_search_process_contract COMMAND test_cuda_search_process)
    set_tests_properties(cuda_search_process_contract PROPERTIES TIMEOUT 20)

    add_test(NAME offline_stratum_miner_loopback
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_offline_stratum_miner_e2e.py"
              "$<TARGET_FILE:offline_stratum_miner>")
    set_tests_properties(offline_stratum_miner_loopback PROPERTIES TIMEOUT 30)

    add_test(NAME loopback_profile_collector
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_profile_loopback_mining.py")
    set_tests_properties(loopback_profile_collector PROPERTIES TIMEOUT 5)

    add_executable(test_stratum_endpoint tests/test_stratum_endpoint.cpp)
    target_compile_features(test_stratum_endpoint PRIVATE cxx_std_20)
    target_include_directories(test_stratum_endpoint PRIVATE include)
    if(WIN32)
      target_link_libraries(test_stratum_endpoint PRIVATE ws2_32)
    endif()
    if(MSVC)
      target_compile_options(test_stratum_endpoint PRIVATE /W4 /WX)
    else()
      target_compile_options(test_stratum_endpoint PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    add_test(NAME stratum_endpoint_contract COMMAND test_stratum_endpoint)

    add_executable(test_stratum_nonce_cursor tests/test_stratum_nonce_cursor.cpp)
    target_compile_features(test_stratum_nonce_cursor PRIVATE cxx_std_20)
    target_include_directories(test_stratum_nonce_cursor PRIVATE include)
    if(MSVC)
      target_compile_options(test_stratum_nonce_cursor PRIVATE /W4 /WX)
    else()
      target_compile_options(test_stratum_nonce_cursor PRIVATE -Wall -Wextra -Werror -pedantic)
    endif()
    add_test(NAME stratum_nonce_cursor_contract COMMAND test_stratum_nonce_cursor)

    if(PEPEPOW_ENABLE_LIVE_POOL_MINER)
      add_executable(test_cuda_search_engine_failure
        tests/test_cuda_search_engine_failure.cpp)
      add_executable(test_cuda_search_engine_cancel
        tests/test_cuda_search_engine_cancel.cpp)
      add_executable(test_cuda_search_engine_candidate
        tests/test_cuda_search_engine_candidate.cpp)
      add_executable(test_cuda_search_engine_stale_candidate
        tests/test_cuda_search_engine_candidate.cpp)
      target_compile_definitions(test_cuda_search_engine_stale_candidate PRIVATE
        PEPEPOW_TEST_CUDA_STALE_CANDIDATE=1)
      foreach(candidate_target IN ITEMS
          test_cuda_search_engine_candidate test_cuda_search_engine_stale_candidate)
        target_compile_features(${candidate_target} PRIVATE cxx_std_20)
        target_include_directories(${candidate_target} PRIVATE include)
        target_link_libraries(${candidate_target} PRIVATE pepepow_core_reference)
      endforeach()
      if(MSVC)
        target_compile_options(test_cuda_search_engine_failure PRIVATE /W4 /WX)
        target_compile_options(test_cuda_search_engine_cancel PRIVATE /W4 /WX)
        target_compile_options(test_cuda_search_engine_candidate PRIVATE /W4 /WX)
        target_compile_options(test_cuda_search_engine_stale_candidate PRIVATE /W4 /WX)
      else()
        target_compile_options(test_cuda_search_engine_failure PRIVATE -Wall -Wextra -Werror -pedantic)
        target_compile_options(test_cuda_search_engine_cancel PRIVATE -Wall -Wextra -Werror -pedantic)
        target_compile_options(test_cuda_search_engine_candidate PRIVATE -Wall -Wextra -Werror -pedantic)
        target_compile_options(test_cuda_search_engine_stale_candidate PRIVATE -Wall -Wextra -Werror -pedantic)
      endif()
      add_test(NAME live_pool_miner_loopback
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_live_pool_miner_loopback.py"
                "$<TARGET_FILE:pepepow-live-cpu-miner>")
      set_tests_properties(live_pool_miner_loopback PROPERTIES TIMEOUT 30)
      add_test(NAME submit_latency_loopback
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_submit_latency_loopback.py"
                "$<TARGET_FILE:pepepow-live-cpu-miner>")
      set_tests_properties(submit_latency_loopback PROPERTIES TIMEOUT 20)
      add_test(NAME live_pool_miner_cuda_product_loopback
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_live_pool_miner_loopback.py"
                "$<TARGET_FILE:pepepow-live-miner>" --supports-cuda
                --cuda-error-engine "$<TARGET_FILE:test_cuda_search_engine_failure>"
                --cuda-cancel-engine "$<TARGET_FILE:test_cuda_search_engine_cancel>"
                --cuda-candidate-engine "$<TARGET_FILE:test_cuda_search_engine_candidate>"
                --cuda-stale-candidate-engine "$<TARGET_FILE:test_cuda_search_engine_stale_candidate>")
      set_tests_properties(live_pool_miner_cuda_product_loopback PROPERTIES TIMEOUT 30)
    endif()
  endif()

endif()
