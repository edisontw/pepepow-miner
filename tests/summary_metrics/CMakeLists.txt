cmake_minimum_required(VERSION 3.20)
project(pepepow_summary_metric_precision LANGUAGES CXX)

include(CTest)

add_executable(test_json_number_precision ../test_json_number_precision.cpp)
target_compile_features(test_json_number_precision PRIVATE cxx_std_17)
target_include_directories(test_json_number_precision PRIVATE ../../include)

if(MSVC)
  target_compile_options(test_json_number_precision PRIVATE /W4 /WX)
else()
  target_compile_options(test_json_number_precision PRIVATE
    -Wall -Wextra -Werror -pedantic)
endif()

if(BUILD_TESTING)
  add_test(NAME summary_metric_precision
    COMMAND test_json_number_precision)
  set_tests_properties(summary_metric_precision PROPERTIES TIMEOUT 5)
endif()
