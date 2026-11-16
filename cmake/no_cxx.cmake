# SPDX-License-Identifier: GPL-3.0-or-later
# Family rule (AGENTS.md rule 4, isleforge D-009 style): C11 only.
# Fails if any C++ source lives under src/ or tests/.
# Script mode: cmake -DSWAT3_ROOT=<repo> -P no_cxx.cmake
file(GLOB_RECURSE _cxx
  ${SWAT3_ROOT}/src/*.cpp ${SWAT3_ROOT}/src/*.cc ${SWAT3_ROOT}/src/*.cxx
  ${SWAT3_ROOT}/src/*.hpp ${SWAT3_ROOT}/src/*.hh ${SWAT3_ROOT}/src/*.hxx
  ${SWAT3_ROOT}/tests/*.cpp ${SWAT3_ROOT}/tests/*.cc ${SWAT3_ROOT}/tests/*.cxx
  ${SWAT3_ROOT}/tests/*.hpp ${SWAT3_ROOT}/tests/*.hh ${SWAT3_ROOT}/tests/*.hxx)
if(_cxx)
  string(REPLACE ";" "\n  " _cxx_list "${_cxx}")
  message(FATAL_ERROR "C++ sources found (C11 only, AGENTS.md rule 4):\n  ${_cxx_list}")
endif()
