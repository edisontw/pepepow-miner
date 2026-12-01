cmake_minimum_required(VERSION 3.20)
project(pepepow_v014_ipc_contract LANGUAGES CXX)

include(CTest)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(Threads REQUIRED)

add_executable(test_cuda_engine_ipc_frame
  ../test_cuda_engine_ipc_frame.cpp)
target_compile_features(test_cuda_engine_ipc_frame PRIVATE cxx_std_20)
target_include_directories(test_cuda_engine_ipc_frame PRIVATE ../../include)

add_executable(test_cuda_engine_ipc_protocol
  ../test_cuda_engine_ipc_protocol.cpp)
target_compile_features(test_cuda_engine_ipc_protocol PRIVATE cxx_std_20)
target_include_directories(test_cuda_engine_ipc_protocol PRIVATE ../../include)

add_executable(test_cuda_matrix_cache_key
  ../test_cuda_matrix_cache_key.cpp)
target_compile_features(test_cuda_matrix_cache_key PRIVATE cxx_std_20)
target_include_directories(test_cuda_matrix_cache_key PRIVATE ../../include)

add_executable(test_cuda_engine_ipc_supervisor_support
  ../test_cuda_engine_ipc_supervisor_support.cpp)
target_compile_features(test_cuda_engine_ipc_supervisor_support PRIVATE cxx_std_20)
target_include_directories(test_cuda_engine_ipc_supervisor_support PRIVATE ../../include)
target_link_libraries(test_cuda_engine_ipc_supervisor_support PRIVATE Threads::Threads)

add_library(pepepow_cuda_engine_ipc_process
  ../../src/cuda_engine_ipc_process.cpp
  ../../src/cuda_engine_ipc_session.cpp)
target_compile_features(pepepow_cuda_engine_ipc_process PUBLIC cxx_std_20)
target_include_directories(pepepow_cuda_engine_ipc_process PUBLIC ../../include)
target_link_libraries(pepepow_cuda_engine_ipc_process PUBLIC Threads::Threads)

add_executable(test_cuda_engine_ipc_process
  ../test_cuda_engine_ipc_process.cpp)
target_compile_features(test_cuda_engine_ipc_process PRIVATE cxx_std_20)
target_include_directories(test_cuda_engine_ipc_process PRIVATE ../../include)
target_link_libraries(test_cuda_engine_ipc_process PRIVATE
  pepepow_cuda_engine_ipc_process Threads::Threads)

add_executable(test_cuda_engine_ipc_session
  ../test_cuda_engine_ipc_session.cpp)
target_compile_features(test_cuda_engine_ipc_session PRIVATE cxx_std_20)
target_include_directories(test_cuda_engine_ipc_session PRIVATE ../../include)
target_link_libraries(test_cuda_engine_ipc_session PRIVATE
  pepepow_cuda_engine_ipc_process Threads::Threads)

add_executable(test_cuda_persistent_search_engine
  ../test_cuda_persistent_search_engine.cpp)
target_compile_features(test_cuda_persistent_search_engine PRIVATE cxx_std_20)
target_include_directories(test_cuda_persistent_search_engine PRIVATE ../../include)
target_link_libraries(test_cuda_persistent_search_engine PRIVATE
  pepepow_cuda_engine_ipc_process Threads::Threads)

add_executable(fake_cuda_persistent_child
  ../fake_cuda_persistent_child.cpp)
target_compile_features(fake_cuda_persistent_child PRIVATE cxx_std_20)
target_include_directories(fake_cuda_persistent_child PRIVATE ../../include)

add_executable(fake_cuda_persistent_engine
  ../fake_cuda_persistent_engine.cpp)
target_compile_features(fake_cuda_persistent_engine PRIVATE cxx_std_20)
target_include_directories(fake_cuda_persistent_engine PRIVATE ../../include)

if(UNIX)
  add_executable(v014_ipc_child_guard ../../tools/v014_ipc_child_guard.cpp)
  target_compile_features(v014_ipc_child_guard PRIVATE cxx_std_20)
endif()

if(MSVC)
  target_compile_options(test_cuda_engine_ipc_frame PRIVATE /W4 /WX)
  target_compile_options(test_cuda_engine_ipc_protocol PRIVATE /W4 /WX)
  target_compile_options(test_cuda_matrix_cache_key PRIVATE /W4 /WX)
  target_compile_options(test_cuda_engine_ipc_supervisor_support PRIVATE /W4 /WX)
  target_compile_options(pepepow_cuda_engine_ipc_process PRIVATE /W4 /WX)
  target_compile_options(test_cuda_engine_ipc_process PRIVATE /W4 /WX)
  target_compile_options(test_cuda_engine_ipc_session PRIVATE /W4 /WX)
  target_compile_options(test_cuda_persistent_search_engine PRIVATE /W4 /WX)
  target_compile_options(fake_cuda_persistent_child PRIVATE /W4 /WX)
  target_compile_options(fake_cuda_persistent_engine PRIVATE /W4 /WX)
else()
  target_compile_options(test_cuda_engine_ipc_frame PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(test_cuda_engine_ipc_protocol PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(test_cuda_matrix_cache_key PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(test_cuda_engine_ipc_supervisor_support PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(pepepow_cuda_engine_ipc_process PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(test_cuda_engine_ipc_process PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(test_cuda_engine_ipc_session PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(test_cuda_persistent_search_engine PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(fake_cuda_persistent_child PRIVATE
    -Wall -Wextra -Werror -pedantic)
  target_compile_options(fake_cuda_persistent_engine PRIVATE
    -Wall -Wextra -Werror -pedantic)
  if(UNIX)
    target_compile_options(v014_ipc_child_guard PRIVATE
      -Wall -Wextra -Werror -pedantic)
  endif()
endif()

if(BUILD_TESTING)
  add_test(NAME cuda_engine_ipc_frame_contract
    COMMAND test_cuda_engine_ipc_frame)
  set_tests_properties(cuda_engine_ipc_frame_contract PROPERTIES TIMEOUT 5)
  add_test(NAME cuda_engine_ipc_message_protocol
    COMMAND test_cuda_engine_ipc_protocol)
  set_tests_properties(cuda_engine_ipc_message_protocol PROPERTIES TIMEOUT 5)
  add_test(NAME cuda_matrix_cache_key_contract
    COMMAND test_cuda_matrix_cache_key)
  set_tests_properties(cuda_matrix_cache_key_contract PROPERTIES TIMEOUT 5)
  add_test(NAME cuda_engine_ipc_supervisor_support
    COMMAND test_cuda_engine_ipc_supervisor_support)
  set_tests_properties(cuda_engine_ipc_supervisor_support PROPERTIES TIMEOUT 5)
  add_test(NAME cuda_engine_fake_child_loopback
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_LIST_DIR}/../test_cuda_engine_ipc_child.py"
            "$<TARGET_FILE:fake_cuda_persistent_child>")
  set_tests_properties(cuda_engine_fake_child_loopback PROPERTIES TIMEOUT 15)
  if(WIN32)
    add_test(NAME cuda_engine_ipc_process_supervisor
      COMMAND test_cuda_engine_ipc_process
              "$<TARGET_FILE:fake_cuda_persistent_child>")
  else()
    add_test(NAME cuda_engine_ipc_process_supervisor
      COMMAND test_cuda_engine_ipc_process
              "$<TARGET_FILE:fake_cuda_persistent_child>"
              "$<TARGET_FILE:v014_ipc_child_guard>")
  endif()
  set_tests_properties(cuda_engine_ipc_process_supervisor PROPERTIES TIMEOUT 40)

  if(WIN32)
    add_test(NAME cuda_engine_ipc_protocol_session
      COMMAND test_cuda_engine_ipc_session
              "$<TARGET_FILE:fake_cuda_persistent_engine>")
  else()
    add_test(NAME cuda_engine_ipc_protocol_session
      COMMAND test_cuda_engine_ipc_session
              "$<TARGET_FILE:fake_cuda_persistent_engine>"
              "$<TARGET_FILE:v014_ipc_child_guard>")
  endif()
  set_tests_properties(cuda_engine_ipc_protocol_session PROPERTIES TIMEOUT 45)

  if(WIN32)
    add_test(NAME cuda_persistent_search_adapter
      COMMAND test_cuda_persistent_search_engine
              "$<TARGET_FILE:fake_cuda_persistent_engine>")
  else()
    add_test(NAME cuda_persistent_search_adapter
      COMMAND test_cuda_persistent_search_engine
              "$<TARGET_FILE:fake_cuda_persistent_engine>"
              "$<TARGET_FILE:v014_ipc_child_guard>")
  endif()
  set_tests_properties(cuda_persistent_search_adapter PROPERTIES TIMEOUT 20)

  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME cuda_engine_ipc_parent_crash_cleanup
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_LIST_DIR}/../test_cuda_engine_ipc_parent_crash.py"
              "$<TARGET_FILE:test_cuda_engine_ipc_process>"
              "$<TARGET_FILE:fake_cuda_persistent_child>"
              "$<TARGET_FILE:v014_ipc_child_guard>")
    set_tests_properties(cuda_engine_ipc_parent_crash_cleanup PROPERTIES TIMEOUT 15)
  elseif(WIN32)
    add_test(NAME cuda_engine_ipc_parent_crash_cleanup
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_LIST_DIR}/../test_cuda_engine_ipc_parent_crash.py"
              "$<TARGET_FILE:test_cuda_engine_ipc_process>"
              "$<TARGET_FILE:fake_cuda_persistent_child>"
              "")
    set_tests_properties(cuda_engine_ipc_parent_crash_cleanup PROPERTIES TIMEOUT 15)
  endif()
endif()
