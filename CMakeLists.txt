cmake_minimum_required(VERSION 3.21)
project(cuantify LANGUAGES CXX)

# Standalone build: cmake -S . -B build -G "NMake Makefiles" [-DCUBAYS_ROOT=<path to Cubays>]
if(NOT CUBAYS_ROOT)
  set(CUBAYS_ROOT "${CMAKE_CURRENT_LIST_DIR}" CACHE PATH "Folder with cmake/CubaysMod.cmake and sdk/ (this repository)")
endif()
include("${CUBAYS_ROOT}/cmake/CubaysMod.cmake")

# Note effects: every file of the folder belongs to it, so an effect is one new file and its line in effects.cpp.
file(GLOB effect_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/effects/*.cpp")

cubays_add_mod(cuantify SOURCES
  ${effect_sources}
  src/cuantify.cpp
  src/cuantify_history.cpp
  src/cuantify_logic.cpp
  src/cuantify_range.cpp
  src/effects_listening.cpp
  src/effects_notes.cpp
  src/effects_popup.cpp
  src/effects_session.cpp
  src/ghost_notes.cpp
  # Cubase adapter: every Cubase internal the mod uses (one unit per category, one touchpoint table)
  src/cubase/adapter.cpp
  src/cubase/touchpoints.cpp
  src/cubase/events.cpp
  src/cubase/midi_editor.cpp
  src/cubase/midi_insert.cpp
  src/cubase/paint.cpp
  src/cubase/event_resize.cpp
  src/cubase/range_midi.cpp
  src/cubase/range_tool.cpp
)

# Standalone pure-logic self-test (zero Cubase dependency). It also checks that cubase.json (the touchpoint table in the
# MODS.md "Merge-ready internals" form) equals what src/cubase/touchpoints.cpp gives. In the monorepo the core's symbols.cpp is
# given too (CORE_MAP_PATH): the symbol kinds come from it; the published mod repository has no core source and skips them.
# Build & run: cmake --build build --target cuantify-selftest && build/cuantify-selftest.exe
# The core's symbol map, when the monorepo has the core source next to the mods (the symbol kinds of cubase.json are taken
# from it); a standalone checkout of this mod has none.
set(core_source "${CMAKE_CURRENT_SOURCE_DIR}/../../Cubays/loader")
set(core_map "${core_source}/src/symbols.cpp")
add_executable(cuantify-selftest EXCLUDE_FROM_ALL
  ${effect_sources}
  src/cuantify_effects_selftest.cpp
  src/cuantify_history.cpp
  src/cuantify_logic.cpp
  src/cuantify_range.cpp
  src/cuantify_selftest.cpp
  src/cubase/touchpoints.cpp
  src/cubase/touchpoints_json.cpp
)
set_target_properties(cuantify-selftest PROPERTIES
  CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
  MSVC_RUNTIME_LIBRARY "MultiThreadedDLL"
)
target_include_directories(cuantify-selftest PRIVATE src)
target_compile_definitions(cuantify-selftest PRIVATE _ITERATOR_DEBUG_LEVEL=0
  "CUBASE_JSON_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/cubase.json\"")
if(EXISTS "${core_map}")
  get_filename_component(core_map "${core_map}" ABSOLUTE)
  target_compile_definitions(cuantify-selftest PRIVATE "CORE_MAP_PATH=\"${core_map}\"")
endif()
target_compile_options(cuantify-selftest PRIVATE /utf-8 /W3 /permissive-)

# Writes or checks cubase.json from the table: cuantify-cubase-json --write <path> | --check <path>
# Build: cmake --build build --target cuantify-cubase-json
add_executable(cuantify-cubase-json EXCLUDE_FROM_ALL
  tests/cubase_json_tool.cpp
  src/cuantify_logic.cpp
  src/cubase/touchpoints.cpp
  src/cubase/touchpoints_json.cpp
)
set_target_properties(cuantify-cubase-json PROPERTIES
  CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON
  MSVC_RUNTIME_LIBRARY "MultiThreadedDLL"
)
target_include_directories(cuantify-cubase-json PRIVATE src)
target_compile_definitions(cuantify-cubase-json PRIVATE _ITERATOR_DEBUG_LEVEL=0)
if(EXISTS "${core_map}")
  target_compile_definitions(cuantify-cubase-json PRIVATE "CORE_MAP_PATH=\"${core_map}\"")
endif()
target_compile_options(cuantify-cubase-json PRIVATE /utf-8 /W3 /permissive-)
