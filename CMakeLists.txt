cmake_minimum_required(VERSION 3.16)
project(cache_eviction_bench VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

add_executable(cache_bench src/main.cpp)
target_include_directories(cache_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(cache_bench PRIVATE Threads::Threads)

add_executable(test_policies tests/test_policies.cpp)
target_include_directories(test_policies PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(test_policies PRIVATE Threads::Threads)

if(MSVC)
  target_compile_options(cache_bench PRIVATE /W4 /O2)
  target_compile_options(test_policies PRIVATE /W4 /O2)
else()
  target_compile_options(cache_bench PRIVATE -Wall -Wextra -Wpedantic -O2)
  target_compile_options(test_policies PRIVATE -Wall -Wextra -Wpedantic -O2)
endif()

enable_testing()
add_test(NAME policy_unit_tests COMMAND test_policies)
add_test(NAME cli_self_test COMMAND cache_bench --self-test)
add_test(NAME cli_trace_replay COMMAND cache_bench --trace ${CMAKE_CURRENT_SOURCE_DIR}/data/sample_arc_trace.txt --cap 16 --json)
