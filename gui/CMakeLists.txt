find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)

set(PEPEPOW_GUI_CUDA_ENGINE "" CACHE FILEPATH
  "Physical CUDA search executable for the opt-in Desktop Alpha loopback test")
set(PEPEPOW_GUI_CUDA_CPU_ORACLE "" CACHE FILEPATH
  "Pinned-Core digest oracle for the opt-in Desktop Alpha CUDA loopback test")
set(PEPEPOW_GUI_CUDA_RUNTIME_DIR "" CACHE PATH
  "CUDA runtime bin directory used by the opt-in Desktop Alpha CUDA loopback test")

add_executable(pepepow-desktop-alpha main.cpp live_cli_backend.cpp)
target_compile_features(pepepow-desktop-alpha PRIVATE cxx_std_20)
target_link_libraries(pepepow-desktop-alpha PRIVATE Qt6::Widgets)
target_compile_options(pepepow-desktop-alpha PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-pedantic>
  $<$<CXX_COMPILER_ID:MSVC>:/W4;/WX>)
if(WIN32 AND BUILD_TESTING AND PEPEPOW_ENABLE_PROCESS_TEST_HOOKS)
  target_compile_definitions(pepepow-desktop-alpha PRIVATE
    PEPEPOW_PROCESS_TEST_HOOKS=1)
endif()

if(BUILD_TESTING)
  add_test(NAME desktop_alpha_mock_smoke COMMAND pepepow-desktop-alpha --self-test-mock)
  set_tests_properties(desktop_alpha_mock_smoke PROPERTIES
    TIMEOUT 5
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_mock_traditional_chinese_smoke
    COMMAND pepepow-desktop-alpha --self-test-mock --self-test-zh)
  set_tests_properties(desktop_alpha_mock_traditional_chinese_smoke PROPERTIES
    TIMEOUT 5
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_tray_smoke COMMAND pepepow-desktop-alpha --self-test-tray)
  set_tests_properties(desktop_alpha_tray_smoke PROPERTIES
    TIMEOUT 5
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_tray_traditional_chinese_smoke
    COMMAND pepepow-desktop-alpha --self-test-tray --self-test-zh)
  set_tests_properties(desktop_alpha_tray_traditional_chinese_smoke PROPERTIES
    TIMEOUT 5
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_settings_persistence_smoke
    COMMAND pepepow-desktop-alpha --self-test-settings)
  set_tests_properties(desktop_alpha_settings_persistence_smoke PROPERTIES
    TIMEOUT 8
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_nvidia_telemetry_parser_smoke
    COMMAND pepepow-desktop-alpha --self-test-telemetry --self-test-en)
  add_test(NAME desktop_alpha_nvidia_telemetry_parser_traditional_chinese_smoke
    COMMAND pepepow-desktop-alpha --self-test-telemetry --self-test-zh)
  set_tests_properties(
    desktop_alpha_nvidia_telemetry_parser_smoke
    desktop_alpha_nvidia_telemetry_parser_traditional_chinese_smoke
    PROPERTIES TIMEOUT 5 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  foreach(scale IN ITEMS 1.0 1.25 1.5 1.75 2.0)
    string(REPLACE "." "_" scale_label "${scale}")
    add_test(NAME desktop_alpha_layout_${scale_label}_english
      COMMAND pepepow-desktop-alpha --self-test-layout --self-test-en)
    add_test(NAME desktop_alpha_layout_${scale_label}_traditional_chinese
      COMMAND pepepow-desktop-alpha --self-test-layout --self-test-zh)
    set_tests_properties(
      desktop_alpha_layout_${scale_label}_english
      desktop_alpha_layout_${scale_label}_traditional_chinese
      PROPERTIES TIMEOUT 10
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=${scale}")
  endforeach()

  add_executable(desktop-alpha-fake-cli tests/fake_live_miner_cli.cpp)
  target_compile_features(desktop-alpha-fake-cli PRIVATE cxx_std_20)
  target_link_libraries(desktop-alpha-fake-cli PRIVATE Qt6::Core)
  target_compile_options(desktop-alpha-fake-cli PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-pedantic>
    $<$<CXX_COMPILER_ID:MSVC>:/W4;/WX>)
  add_test(NAME desktop_alpha_cli_process_smoke
    COMMAND pepepow-desktop-alpha --self-test-cli "$<TARGET_FILE:desktop-alpha-fake-cli>")
  set_tests_properties(desktop_alpha_cli_process_smoke PROPERTIES
    TIMEOUT 8
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_cli_cuda_persistent_mode_smoke
    COMMAND pepepow-desktop-alpha --self-test-cli-cuda-persistent-mode
            "$<TARGET_FILE:desktop-alpha-fake-cli>" --self-test-en)
  add_test(NAME desktop_alpha_cli_cuda_persistent_mode_traditional_chinese_smoke
    COMMAND pepepow-desktop-alpha --self-test-cli-cuda-persistent-mode
            "$<TARGET_FILE:desktop-alpha-fake-cli>" --self-test-zh)
  set_tests_properties(
    desktop_alpha_cli_cuda_persistent_mode_smoke
    desktop_alpha_cli_cuda_persistent_mode_traditional_chinese_smoke
    PROPERTIES TIMEOUT 8 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_cli_exit_smoke
    COMMAND pepepow-desktop-alpha --self-test-cli-exit "$<TARGET_FILE:desktop-alpha-fake-cli>")
  set_tests_properties(desktop_alpha_cli_exit_smoke PROPERTIES
    TIMEOUT 10
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_cli_reconnect_smoke
    COMMAND pepepow-desktop-alpha --self-test-cli-reconnect "$<TARGET_FILE:desktop-alpha-fake-cli>")
  set_tests_properties(desktop_alpha_cli_reconnect_smoke PROPERTIES
    TIMEOUT 8
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_cli_reconnect_traditional_chinese_smoke
    COMMAND pepepow-desktop-alpha --self-test-cli-reconnect "$<TARGET_FILE:desktop-alpha-fake-cli>" --self-test-zh)
  set_tests_properties(desktop_alpha_cli_reconnect_traditional_chinese_smoke PROPERTIES
    TIMEOUT 8
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_cli_search_failure_status_smoke
    COMMAND pepepow-desktop-alpha --self-test-cli-reconnect
            "$<TARGET_FILE:desktop-alpha-fake-cli>" --self-test-search-failure)
  set_tests_properties(desktop_alpha_cli_search_failure_status_smoke PROPERTIES
    TIMEOUT 8
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_test(NAME desktop_alpha_cli_search_failure_status_traditional_chinese_smoke
    COMMAND pepepow-desktop-alpha --self-test-cli-reconnect
            "$<TARGET_FILE:desktop-alpha-fake-cli>" --self-test-search-failure --self-test-zh)
  set_tests_properties(desktop_alpha_cli_search_failure_status_traditional_chinese_smoke PROPERTIES
    TIMEOUT 8
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  if(WIN32)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME desktop_alpha_cli_start_failure_smoke
      COMMAND pepepow-desktop-alpha --self-test-cli-start-failure --self-test-en)
    add_test(NAME desktop_alpha_cli_start_failure_traditional_chinese_smoke
      COMMAND pepepow-desktop-alpha --self-test-cli-start-failure --self-test-zh)
    set_tests_properties(
      desktop_alpha_cli_start_failure_smoke
      desktop_alpha_cli_start_failure_traditional_chinese_smoke
      PROPERTIES TIMEOUT 8 ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(PEPEPOW_ENABLE_PROCESS_TEST_HOOKS)
      add_test(NAME desktop_alpha_process_containment_fail_closed
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_process_containment_fail_closed.py"
                "$<TARGET_FILE:pepepow-desktop-alpha>"
                "$<TARGET_FILE:desktop-alpha-fake-cli>")
      set_tests_properties(desktop_alpha_process_containment_fail_closed PROPERTIES
        TIMEOUT 12
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    add_test(NAME desktop_alpha_gui_crash_cleans_cli
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_gui_crash_cleans_cli.py"
              "$<TARGET_FILE:pepepow-desktop-alpha>"
              "$<TARGET_FILE:desktop-alpha-fake-cli>")
    set_tests_properties(desktop_alpha_gui_crash_cleans_cli PROPERTIES
      TIMEOUT 15
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME desktop_alpha_cli_exit_cleans_grandchild
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli_exit_cleans_grandchild.py"
              "$<TARGET_FILE:pepepow-desktop-alpha>"
              "$<TARGET_FILE:desktop-alpha-fake-cli>")
    set_tests_properties(desktop_alpha_cli_exit_cleans_grandchild PROPERTIES
      TIMEOUT 15
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME desktop_alpha_nested_job_process_tree
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_nested_job_process_tree.py"
              "$<TARGET_FILE:pepepow-desktop-alpha>"
              "$<TARGET_FILE:desktop-alpha-fake-cli>")
    set_tests_properties(desktop_alpha_nested_job_process_tree PROPERTIES
      TIMEOUT 20
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME desktop_alpha_cli_repeated_start_stop_smoke
      COMMAND pepepow-desktop-alpha --self-test-cli-repeat
              "$<TARGET_FILE:desktop-alpha-fake-cli>")
    set_tests_properties(desktop_alpha_cli_repeated_start_stop_smoke PROPERTIES
      TIMEOUT 18
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()

  if(PEPEPOW_ENABLE_LIVE_POOL_MINER)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    add_test(NAME desktop_alpha_live_cli_loopback
      COMMAND "${Python3_EXECUTABLE}"
              "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_live_cli_process_loopback.py"
              "$<TARGET_FILE:pepepow-desktop-alpha>"
              "$<TARGET_FILE:pepepow-live-cpu-miner>")
    set_tests_properties(desktop_alpha_live_cli_loopback PROPERTIES
      TIMEOUT 15
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    if(PEPEPOW_GUI_CUDA_ENGINE OR PEPEPOW_GUI_CUDA_CPU_ORACLE OR
       PEPEPOW_GUI_CUDA_RUNTIME_DIR)
      if(NOT EXISTS "${PEPEPOW_GUI_CUDA_ENGINE}" OR
         NOT EXISTS "${PEPEPOW_GUI_CUDA_CPU_ORACLE}" OR
         NOT IS_DIRECTORY "${PEPEPOW_GUI_CUDA_RUNTIME_DIR}")
        message(FATAL_ERROR
          "The opt-in CUDA GUI loopback requires existing engine/oracle files and a CUDA runtime directory")
      endif()
      add_test(NAME desktop_alpha_cuda_live_cli_loopback
        COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cuda_live_cli_loopback.py"
                "$<TARGET_FILE:pepepow-desktop-alpha>"
                "$<TARGET_FILE:pepepow-live-miner>"
                "${PEPEPOW_GUI_CUDA_ENGINE}"
                "${PEPEPOW_GUI_CUDA_CPU_ORACLE}")
      set_tests_properties(desktop_alpha_cuda_live_cli_loopback PROPERTIES
        TIMEOUT 90
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION
          "PATH=path_list_prepend:${PEPEPOW_GUI_CUDA_RUNTIME_DIR}")
    endif()
  endif()
endif()
