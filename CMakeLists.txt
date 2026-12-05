cmake_minimum_required(VERSION 3.21)
project(cuantify LANGUAGES CXX)

# Standalone build: cmake -S . -B build -G "NMake Makefiles" [-DCUBAYS_ROOT=<path to Cubays>]
if(NOT CUBAYS_ROOT)
  set(CUBAYS_ROOT "${CMAKE_CURRENT_LIST_DIR}" CACHE PATH "Folder with cmake/CubaysMod.cmake and sdk/ (this repository)")
endif()
include("${CUBAYS_ROOT}/cmake/CubaysMod.cmake")

cubays_add_mod(cuantify SOURCES
  src/cuantify.cpp
  src/cuantify_logic.cpp
)

# Standalone pure-logic self-test (zero Cubase dependency).
# Build & run: cmake --build build --target cuantify-selftest && build/cuantify-selftest.exe
add_executable(cuantify-selftest EXCLUDE_FROM_ALL
  src/cuantify_logic.cpp
  src/cuantify_selftest.cpp
)
set_target_properties(cuantify-selftest PROPERTIES
  CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
  MSVC_RUNTIME_LIBRARY "MultiThreadedDLL"
)
target_compile_definitions(cuantify-selftest PRIVATE _ITERATOR_DEBUG_LEVEL=0)
target_compile_options(cuantify-selftest PRIVATE /utf-8 /W3 /permissive-)
