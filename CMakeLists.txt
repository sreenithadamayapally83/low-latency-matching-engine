cmake_minimum_required(VERSION 3.20)
project(MatchingEngine VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_library(matching_core INTERFACE)
target_include_directories(matching_core INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(matching_core INTERFACE Threads::Threads)
endif()

add_executable(matching_engine src/main.cpp)
target_link_libraries(matching_engine PRIVATE matching_core)
if(MSVC)
    target_compile_options(matching_engine PRIVATE /W4 /wd4324 /O2)
else()
    target_compile_options(matching_engine PRIVATE -O3 -Wall -Wextra)
endif()

enable_testing()
add_executable(matching_tests
    tests/test_arena_spsc.cpp
    tests/test_orderbook.cpp
)
target_link_libraries(matching_tests PRIVATE matching_core GTest::gtest_main)
if(MSVC)
    target_compile_options(matching_tests PRIVATE /W4 /wd4324 /O2)
else()
    target_compile_options(matching_tests PRIVATE -O2 -Wall -Wextra)
endif()

include(GoogleTest)
gtest_discover_tests(matching_tests)
