cmake_minimum_required(VERSION 3.20)
project(math_expr CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_library(math_expr STATIC math_expr.cpp math_expr_jit.cpp math_expr.hpp math_expr_internal.hpp)
target_include_directories(math_expr PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

if(MSVC)
	target_compile_options(math_expr PRIVATE /W4 /utf-8)
else()
	target_compile_options(math_expr PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(math_expr_demo main.cpp)
target_link_libraries(math_expr_demo PRIVATE math_expr)
if(MSVC)
	target_compile_options(math_expr_demo PRIVATE /W4 /utf-8)
endif()
