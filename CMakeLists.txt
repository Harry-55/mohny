cmake_minimum_required(VERSION 3.20)
project(mohny CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

# heat cube 網頁樣板在建置時嵌入執行檔;樣板改動會自動重新產生
set(HEATCUBE_SRC ${CMAKE_SOURCE_DIR}/sim/assets/heatcube.html)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HEATCUBE_SRC})
file(READ ${HEATCUBE_SRC} MOHNY_HEATCUBE_HTML)
configure_file(sim/assets/heatcube_asset.hpp.in ${CMAKE_BINARY_DIR}/generated/mohny/heatcube_asset.hpp @ONLY)

# 模擬核心 + 演化(函式庫),與 CLI 分離
add_library(mohny_core
  sim/src/json.cpp
  sim/src/rules.cpp
  sim/src/game.cpp
  sim/src/policy.cpp
  sim/src/genome.cpp
  sim/src/battle.cpp
  sim/src/evolution.cpp
  sim/src/balance.cpp
  sim/src/report.cpp
  sim/src/describe.cpp
)
target_include_directories(mohny_core PUBLIC sim/include PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_compile_options(mohny_core PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(mohny_core PUBLIC Threads::Threads)

add_executable(mohny sim/src/main.cpp)
target_link_libraries(mohny PRIVATE mohny_core)
target_compile_options(mohny PRIVATE -Wall -Wextra -Wpedantic)

enable_testing()
add_executable(mohny_tests sim/tests/tests.cpp)
target_link_libraries(mohny_tests PRIVATE mohny_core)
add_test(NAME mohny_tests COMMAND mohny_tests)
