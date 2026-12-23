cmake_minimum_required(VERSION 3.16)
project(cache_eviction_bench VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(cache_bench src/main.cpp)
if(MSVC)
  target_compile_options(cache_bench PRIVATE /W4 /O2)
else()
  target_compile_options(cache_bench PRIVATE -Wall -Wextra -Wpedantic -O2)
endif()

enable_testing()
add_test(NAME cache_bench_smoke COMMAND cache_bench --self-test)
