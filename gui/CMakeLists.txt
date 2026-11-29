find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)

add_executable(pepepow-desktop-alpha main.cpp live_cli_backend.cpp)
target_compile_features(pepepow-desktop-alpha PRIVATE cxx_std_20)
target_link_libraries(pepepow-desktop-alpha PRIVATE Qt6::Widgets)
target_compile_options(pepepow-desktop-alpha PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall;-Wextra;-Werror;-pedantic>
  $<$<CXX_COMPILER_ID:MSVC>:/W4;/WX>)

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
  endif()
endif()
