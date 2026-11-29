find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets)

add_executable(pepepow-desktop-alpha main.cpp)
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
endif()
