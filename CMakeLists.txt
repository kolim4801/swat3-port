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

# Canonical component order (ARCHITECTURE.md): mirrored by swat3_components()
# in src/core/core.c and guarded by tests/test_components.c.
set(SWAT3_COMPONENTS core vfs fmt render sim ai sa ui input net platform)

foreach(comp IN LISTS SWAT3_COMPONENTS)
  add_library(swat3_${comp} STATIC src/${comp}/${comp}.c)
  target_include_directories(swat3_${comp} PUBLIC src)
endforeach()

# Engine entry point. Asset-free identity smoke at L0; the SDL2 window +
# fixed-tick loop arrive with L0-2 (platform/, MASTER-PLAN §8).
add_executable(swat3port src/main.c)
target_link_libraries(swat3port PRIVATE swat3_core)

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
