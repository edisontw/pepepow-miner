cmake_minimum_required(VERSION 3.20)
project(pepepow_q28_research C)

set(PEPEPOW_CORE_SOURCE_DIR "" CACHE PATH "Clean pinned PEPEPOW Core checkout")
set(PEPEPOW_OPENLIBM_SOURCE_DIR "" CACHE PATH "Clean pinned OpenLibm checkout")
set(PEPEPOW_OPENLIBM_LIBRARY "" CACHE FILEPATH "Static library built from pinned OpenLibm")
find_package(Git REQUIRED)

function(require_pin path expected)
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${path}" rev-parse HEAD
    RESULT_VARIABLE result OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE)
  execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${path}" status --porcelain --untracked-files=all
    RESULT_VARIABLE status_result OUTPUT_VARIABLE status OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT result EQUAL 0 OR NOT status_result EQUAL 0 OR NOT head STREQUAL expected OR status)
    message(FATAL_ERROR "Dependency must be clean at ${expected}: ${path}")
  endif()
endfunction()

require_pin("${PEPEPOW_CORE_SOURCE_DIR}" "bc08108ceccd957c79040dc7fedc1d56d8d47f97")
require_pin("${PEPEPOW_OPENLIBM_SOURCE_DIR}" "9fbeafcd4f1b6ef6aa3946c1c8faead50f38a94d")
if(NOT EXISTS "${PEPEPOW_OPENLIBM_LIBRARY}")
  message(FATAL_ERROR "A pinned OpenLibm static library is required")
endif()
if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
  message(FATAL_ERROR "The research probe requires a GNU-compatible strict FP compiler")
endif()

set(crypto "${PEPEPOW_CORE_SOURCE_DIR}/src/crypto")
add_executable(pepepow-q28-core-probe q28_core_probe.c
  "${crypto}/blake3.c" "${crypto}/blake3_dispatch.c" "${crypto}/blake3_portable.c")
target_compile_features(pepepow-q28-core-probe PRIVATE c_std_11)
target_include_directories(pepepow-q28-core-probe PRIVATE "${crypto}"
  "${PEPEPOW_OPENLIBM_SOURCE_DIR}/include")
target_compile_definitions(pepepow-q28-core-probe PRIVATE HAVE_OPENLIBM=1
  "PEPEPOW_CORE_HOOHASH_C_PATH=\"${crypto}/hoohash/hoohash.c\"")
target_compile_options(pepepow-q28-core-probe PRIVATE
  -fno-fast-math -ffp-contract=off -frounding-math -fno-builtin)
target_link_libraries(pepepow-q28-core-probe PRIVATE "${PEPEPOW_OPENLIBM_LIBRARY}" m)

add_executable(pepepow-hybrid-q28-core-probe hybrid_q28_core_probe.c
  "${crypto}/blake3.c" "${crypto}/blake3_dispatch.c" "${crypto}/blake3_portable.c")
target_compile_features(pepepow-hybrid-q28-core-probe PRIVATE c_std_11)
target_include_directories(pepepow-hybrid-q28-core-probe PRIVATE "${crypto}"
  "${PEPEPOW_OPENLIBM_SOURCE_DIR}/include")
target_compile_definitions(pepepow-hybrid-q28-core-probe PRIVATE HAVE_OPENLIBM=1
  "PEPEPOW_CORE_HOOHASH_C_PATH=\"${crypto}/hoohash/hoohash.c\"")
target_compile_options(pepepow-hybrid-q28-core-probe PRIVATE
  -fno-fast-math -ffp-contract=off -frounding-math -fno-builtin)
target_link_libraries(pepepow-hybrid-q28-core-probe PRIVATE "${PEPEPOW_OPENLIBM_LIBRARY}" m)
