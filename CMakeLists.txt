cmake_minimum_required(VERSION 3.16)
project(plt LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Header-only platform library.
add_library(plt INTERFACE)
target_include_directories(plt INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_options(plt INTERFACE -Wall -Wextra)

add_executable(plt_backtest src/plt_backtest.cpp)
target_link_libraries(plt_backtest PRIVATE plt)

add_executable(plt_paper src/plt_paper.cpp)
target_link_libraries(plt_paper PRIVATE plt)

enable_testing()
add_executable(plt_tests
  tests/main.cpp
  tests/test_matching.cpp
  tests/test_portfolio.cpp
  tests/test_risk.cpp
  tests/test_analytics.cpp
  tests/test_feed.cpp)
target_link_libraries(plt_tests PRIVATE plt)
add_test(NAME plt_tests COMMAND plt_tests)
