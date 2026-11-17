# SPDX-License-Identifier: GPL-3.0-or-later
# swat3port build skeleton (L0-1): C11, CMake + Ninja, family warn level.
# The src/ tree mirrors ARCHITECTURE.md 1:1 — one static lib per component.
cmake_minimum_required(VERSION 3.20)
project(swat3port VERSION 0.0.1 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(SWAT3_SANITIZE "ASan+UBSan" OFF)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
  if(SWAT3_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
  endif()
endif()

# SDL2 (D-001): window/input/timer layer, KMSDRM- and dummy-driver-capable.
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)

# Canonical component order (ARCHITECTURE.md): mirrored by swat3_components()
# in src/core/core.c and guarded by tests/test_components.c.
set(SWAT3_COMPONENTS core vfs fmt render sim ai sa ui input net platform)

foreach(comp IN LISTS SWAT3_COMPONENTS)
  add_library(swat3_${comp} STATIC src/${comp}/${comp}.c)
  target_include_directories(swat3_${comp} PUBLIC src)
endforeach()

# L0-2: core owns loop/settings/logging, platform owns SDL2 (ARCHITECTURE.md).
# L0-5: + replay hash primitive (D-009) — dependency-free by design, callers
# pass fields, so core never grows an include on the layers above it.
target_sources(swat3_core PRIVATE
  src/core/log.c src/core/settings.c src/core/loop.c src/core/replay.c)
target_link_libraries(swat3_fmt PUBLIC m)
target_link_libraries(swat3_platform PUBLIC PkgConfig::SDL2 swat3_core)

# L0-3: render = one scene API + GLES2 present path + software rasterizer,
# both first-class (MASTER-PLAN §4). SDL2 via render's own backends only —
# the public render.h stays SDL-free (window handed over as void*).
target_sources(swat3_render PRIVATE
  src/render/scene.c src/render/gles2.c src/render/soft.c)
target_link_libraries(swat3_render PRIVATE PkgConfig::SDL2 swat3_core)

# L0-4: input = mouse+KB path + data-driven SDL GameController mapping +
# aim assist as a separate pure stage (MASTER-PLAN §4.1: mapping layer
# ONLY). SDL2 stays inside input.c; assist.c is pure math.
target_sources(swat3_input PRIVATE src/input/assist.c)
target_link_libraries(swat3_input PRIVATE PkgConfig::SDL2 swat3_core m)

# Engine entry point. Asset-free smoke at L0: settings load + SDL2 window +
# fixed-tick loop (L0-2) rendering the test-pattern scene over the selected
# present path (L0-3). --ticks N exits headless (dummy).
add_executable(swat3port src/main.c)
target_link_libraries(swat3port PRIVATE
  swat3_platform swat3_core swat3_render swat3_input)

enable_testing()
add_subdirectory(tests)

# Gates. check-clean: clean-room scan of the tree (AGENTS.md rule 1, LEGAL.md),
# also registered as a ctest (label "clean"). perf-check: perf-labeled ctest
# suite — VIM1S budgets (MASTER-PLAN §7) become regression gates from L2 on,
# so the label starts with the documentation anchor only at L0.
add_custom_target(check-clean
  COMMAND /bin/sh ${CMAKE_SOURCE_DIR}/tools/check-clean.sh ${CMAKE_SOURCE_DIR}
  USES_TERMINAL)
add_custom_target(perf-check
  COMMAND ${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_BINARY_DIR} -L perf --output-on-failure
  USES_TERMINAL)
