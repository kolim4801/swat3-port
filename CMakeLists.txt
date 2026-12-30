# SPDX-License-Identifier: GPL-3.0-or-later
# swat3port build: C11, CMake + Ninja, family warn level.
# The src/ tree mirrors ARCHITECTURE.md 1:1 — one static lib per component.
cmake_minimum_required(VERSION 3.20)
project(swat3port VERSION 1.0.3 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(APPLE)
  # The macOS SDK hides interfaces such as mkdtemp in strict POSIX mode.
  add_compile_definitions(_DARWIN_C_SOURCE)
  # Match Linux replay rounding on multiply-add expressions.
  add_compile_options(-ffp-contract=off)
endif()

option(SWAT3_BUILD_INSTALLER "Build graphical 1-click setup wizard" ON)
option(SWAT3_SANITIZE "ASan+UBSan" OFF)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic)
  if(SWAT3_SANITIZE)
    add_compile_definitions(SWAT3_LSAN=1)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
  endif()
endif()

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
# Sources include SDL2 headers as <SDL2/...>, so expose their parent directory.
foreach(_sdl2_include IN LISTS SDL2_INCLUDE_DIRS)
  if(_sdl2_include MATCHES "[/\\\\]SDL2$")
    get_filename_component(_sdl2_parent "${_sdl2_include}" DIRECTORY)
    target_include_directories(PkgConfig::SDL2 INTERFACE "${_sdl2_parent}")
  endif()
endforeach()
option(SWAT3_WITH_VORBISFILE "Link libvorbisfile for Ogg/Vorbis decoding when available" ON)
set(SWAT3_USE_VORBISFILE FALSE)
if(SWAT3_WITH_VORBISFILE)
  pkg_check_modules(VORBISFILE QUIET IMPORTED_TARGET vorbisfile)
  if(VORBISFILE_FOUND)
    include(CheckCSourceCompiles)
    set(CMAKE_REQUIRED_LIBRARIES PkgConfig::VORBISFILE)
    check_c_source_compiles(
      "#define OV_EXCLUDE_STATIC_CALLBACKS 1\n#include <vorbis/vorbisfile.h>\nint main(void){OggVorbis_File *f = 0; return f ? ov_clear(f) : 0;}\n"
      SWAT3_VORBISFILE_LINKS)
    unset(CMAKE_REQUIRED_LIBRARIES)
    if(SWAT3_VORBISFILE_LINKS)
      set(SWAT3_USE_VORBISFILE TRUE)
    endif()
  endif()
endif()

option(SWAT3_WITH_LIBAV "Enable runtime dlopen FFmpeg AVI playback when headers exist" ON)
if(SWAT3_WITH_LIBAV)
  set(_swat3_libav_candidates)
  if(CMAKE_CROSSCOMPILING)
    if(SWAT3_LIBAV_INCLUDE_DIR AND EXISTS "${SWAT3_LIBAV_INCLUDE_DIR}/libavformat/avformat.h")
      set(_swat3_libav_user_dirs "${SWAT3_LIBAV_INCLUDE_DIR}")
      list(APPEND _swat3_libav_candidates _swat3_libav_user_dirs)
      set(_swat3_libav_probe TRUE)
    endif()
    if(NOT "$ENV{PKG_CONFIG_LIBDIR}" STREQUAL "" OR NOT "$ENV{PKG_CONFIG_SYSROOT_DIR}" STREQUAL "")
      pkg_check_modules(SWAT3_LIBAV_PKG QUIET libavformat libavcodec libavutil)
      if(SWAT3_LIBAV_PKG_FOUND)
        list(APPEND _swat3_libav_candidates SWAT3_LIBAV_PKG_INCLUDE_DIRS)
        set(_swat3_libav_probe TRUE)
      endif()
    endif()
    if(CMAKE_SYSROOT OR CMAKE_FIND_ROOT_PATH)
      unset(_swat3_sysroot_libav CACHE)
      find_path(_swat3_sysroot_libav libavformat/avformat.h ONLY_CMAKE_FIND_ROOT_PATH)
      if(_swat3_sysroot_libav)
        list(APPEND _swat3_libav_candidates _swat3_sysroot_libav)
        set(_swat3_libav_probe TRUE)
      endif()
    endif()
    set(_swat3_libav_default_dirs "")
    list(APPEND _swat3_libav_candidates _swat3_libav_default_dirs)
    set(_swat3_libav_probe TRUE)
  else()
    if(SWAT3_LIBAV_INCLUDE_DIR AND EXISTS "${SWAT3_LIBAV_INCLUDE_DIR}/libavformat/avformat.h")
      set(_swat3_libav_user_dirs "${SWAT3_LIBAV_INCLUDE_DIR}")
      list(APPEND _swat3_libav_candidates _swat3_libav_user_dirs)
    endif()
    set(_swat3_libav_default_dirs "")
    list(APPEND _swat3_libav_candidates _swat3_libav_default_dirs)
    if(PKG_CONFIG_FOUND)
      pkg_check_modules(SWAT3_LIBAV_PKG QUIET libavformat libavcodec libavutil)
      if(SWAT3_LIBAV_PKG_FOUND)
        list(APPEND _swat3_libav_candidates SWAT3_LIBAV_PKG_INCLUDE_DIRS)
      endif()
    endif()
    unset(_swat3_native_libav CACHE)
    find_path(_swat3_native_libav libavformat/avformat.h HINTS /opt/homebrew/include /usr/local/include)
    if(_swat3_native_libav)
      list(APPEND _swat3_libav_candidates _swat3_native_libav)
    endif()
    set(_swat3_libav_probe TRUE)
  endif()
  function(swat3_check_libav cfg result _swat3_libav_include_dirs)
    if(NOT cfg STREQUAL "")
      set(CMAKE_TRY_COMPILE_CONFIGURATION "${cfg}")
    endif()
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    set(_probe_src "${CMAKE_BINARY_DIR}/CMakeFiles/${result}.c")
    file(WRITE "${_probe_src}" [=[
    #define _POSIX_C_SOURCE 200809L
    #include <dlfcn.h>
    #include <libavformat/avformat.h>
    #include <libavcodec/avcodec.h>
    #include <libavutil/avutil.h>
  ]=])
    file(APPEND "${_probe_src}" "int main(void) { return dlopen(0, RTLD_NOW) == 0; }\n")
    set(_cmake_flags)
    if(_swat3_libav_include_dirs AND NOT _swat3_libav_include_dirs MATCHES "-NOTFOUND$")
      string(REPLACE ";" "\\;" _probe_include_dirs "${_swat3_libav_include_dirs}")
      list(APPEND _cmake_flags "-DINCLUDE_DIRECTORIES=${_probe_include_dirs}")
    endif()
    unset(_ok CACHE)
    unset(_ok)
    try_compile(_ok "${CMAKE_BINARY_DIR}/CMakeFiles/${result}"
      "${_probe_src}" CMAKE_FLAGS ${_cmake_flags}
      LINK_LIBRARIES ${CMAKE_DL_LIBS})
    file(REMOVE "${_probe_src}")
    set(${result} "${_ok}" PARENT_SCOPE)
  endfunction()
  function(swat3_find_libav cfg result)
    set(_found FALSE)
    foreach(_candidate IN LISTS _swat3_libav_candidates)
      swat3_check_libav("${cfg}" "${result}" "${${_candidate}}")
      if(${result})
        set(_found TRUE)
        set(_swat3_libav_include_dirs "${${_candidate}}" PARENT_SCOPE)
        break()
      endif()
    endforeach()
    if(NOT _found)
      set(_swat3_libav_include_dirs "" PARENT_SCOPE)
    endif()
    set(${result} "${_found}" PARENT_SCOPE)
  endfunction()
endif()

set(SWAT3_COMPONENTS core vfs fmt render sim ai sa ui input net platform)

foreach(comp IN LISTS SWAT3_COMPONENTS)
  add_library(swat3_${comp} STATIC src/${comp}/${comp}.c)
  target_include_directories(swat3_${comp} PUBLIC src)
endforeach()

target_sources(swat3_core PRIVATE
  src/core/log.c src/core/settings.c src/core/loop.c src/core/replay.c src/core/movie.c)
if(SWAT3_WITH_LIBAV AND _swat3_libav_probe)
  if(CMAKE_CONFIGURATION_TYPES)
    foreach(cfg IN LISTS CMAKE_CONFIGURATION_TYPES)
      set(_libav_probe "SWAT3_LIBAV_DLOPEN_LINKS_${cfg}")
      swat3_find_libav("${cfg}" "${_libav_probe}")
      if(${_libav_probe})
        target_compile_definitions(swat3_core PRIVATE "$<$<CONFIG:${cfg}>:SWAT3_HAVE_LIBAV_HEADERS=1>")
        if(_swat3_libav_include_dirs AND NOT _swat3_libav_include_dirs MATCHES "-NOTFOUND$")
          foreach(_libav_include_dir IN LISTS _swat3_libav_include_dirs)
            target_include_directories(swat3_core PRIVATE "$<$<CONFIG:${cfg}>:${_libav_include_dir}>")
          endforeach()
        endif()
        target_link_libraries(swat3_core PRIVATE "$<$<CONFIG:${cfg}>:${CMAKE_DL_LIBS}>")
      endif()
    endforeach()
  else()
    string(TOUPPER "${CMAKE_BUILD_TYPE}" SWAT3_BUILD_TYPE_UPPER)
    if(SWAT3_BUILD_TYPE_UPPER)
      set(SWAT3_LIBAV_VAR "SWAT3_LIBAV_DLOPEN_LINKS_${SWAT3_BUILD_TYPE_UPPER}")
    else()
      set(SWAT3_LIBAV_VAR "SWAT3_LIBAV_DLOPEN_LINKS_DEFAULT")
    endif()
    swat3_find_libav("${CMAKE_BUILD_TYPE}" "${SWAT3_LIBAV_VAR}")
    if(${SWAT3_LIBAV_VAR})
      target_compile_definitions(swat3_core PRIVATE SWAT3_HAVE_LIBAV_HEADERS=1)
      if(_swat3_libav_include_dirs AND NOT _swat3_libav_include_dirs MATCHES "-NOTFOUND$")
        target_include_directories(swat3_core PRIVATE ${_swat3_libav_include_dirs})
      endif()
      target_link_libraries(swat3_core PRIVATE ${CMAKE_DL_LIBS})
    endif()
  endif()
endif()
target_sources(swat3_vfs PRIVATE src/vfs/mods.c)
target_link_libraries(swat3_vfs PUBLIC swat3_core)
target_link_libraries(swat3_fmt PUBLIC m)
if(SWAT3_USE_VORBISFILE)
  target_link_libraries(swat3_fmt PRIVATE PkgConfig::VORBISFILE)
  target_compile_definitions(swat3_fmt PRIVATE SWAT3_HAVE_VORBISFILE=1)
endif()
target_sources(swat3_fmt PRIVATE
  src/fmt/jpeg.c src/fmt/ogg.c src/fmt/stream.c src/fmt/mission.c src/fmt/shell.c
  src/fmt/swat4_ini.c src/fmt/ue2pkg.c src/fmt/swat4_s4m.c src/fmt/swat4_ukx.c)
target_link_libraries(swat3_platform PUBLIC PkgConfig::SDL2 swat3_core)

target_sources(swat3_render PRIVATE
  src/render/scene.c src/render/gles2.c src/render/soft.c src/render/raster3d.c
  src/render/gpu_world.c src/render/decals.c src/render/sky.c)
target_link_libraries(swat3_render PUBLIC swat3_fmt swat3_vfs m
  PRIVATE PkgConfig::SDL2 swat3_core Threads::Threads)

target_link_libraries(swat3_sa PUBLIC swat3_fmt m Threads::Threads)
add_library(swat3_audio STATIC src/sa/audio.c src/sa/dialog.c src/sa/music.c)
target_include_directories(swat3_audio PUBLIC src)
target_link_libraries(swat3_audio PUBLIC swat3_sim swat3_sa swat3_vfs swat3_core PkgConfig::SDL2)
target_link_libraries(swat3_sim PUBLIC swat3_sa swat3_ai swat3_fmt swat3_vfs swat3_input swat3_core m)
target_link_libraries(swat3_sim PRIVATE PkgConfig::SDL2)
target_sources(swat3_sim PRIVATE src/sim/campaign.c src/sim/objectives.c src/sim/text.c src/sim/movescript.c src/sim/weapons.c src/sim/ballistics.c src/sim/items.c src/sim/roster.c src/sim/swat4_equip.c src/sim/tactical_hud.c src/sim/char_anim.c src/sim/mp.c src/sim/world_entities.c src/sim/physics_fx.c)
target_sources(swat3_ai PRIVATE src/ai/tactical_graph.c)
target_link_libraries(swat3_ai PUBLIC swat3_sa swat3_fmt m PRIVATE PkgConfig::SDL2)
target_sources(swat3_ui PRIVATE src/ui/career.c src/ui/console.c)
target_link_libraries(swat3_ui PUBLIC swat3_sim swat3_net swat3_render swat3_core m)
target_link_libraries(swat3_ui PRIVATE PkgConfig::SDL2)
target_sources(swat3_net PRIVATE src/net/voip.c)
target_link_libraries(swat3_net PUBLIC swat3_input swat3_core)
if(WIN32)
  target_link_libraries(swat3_net PUBLIC ws2_32 bcrypt)
endif()
target_link_libraries(swat3_audio PRIVATE swat3_net)

target_sources(swat3_input PRIVATE src/input/assist.c)
target_link_libraries(swat3_input PRIVATE PkgConfig::SDL2 swat3_core m)

add_executable(swat3port src/main.c)
target_link_libraries(swat3port PRIVATE
  swat3_ui swat3_sim swat3_ai swat3_sa swat3_audio swat3_net
  swat3_platform swat3_core swat3_render swat3_fmt swat3_vfs swat3_input m)

if(MINGW)
  target_link_options(swat3port PRIVATE -Wl,--stack,16777216)
endif()

if(SWAT3_BUILD_INSTALLER)
  add_executable(swat3-setup-gui installer/swat3_setup_spec.c
    installer/gogsetup/gogsetup_core.c installer/gogsetup/gogsetup_ui.c
    installer/gogsetup/gogsetup_wizard.c)
  target_compile_definitions(swat3-setup-gui PRIVATE SWAT3_SETUP_VERSION="${PROJECT_VERSION}")
  target_link_libraries(swat3-setup-gui PRIVATE PkgConfig::SDL2 Threads::Threads)
  if(WIN32)
    target_link_options(swat3-setup-gui PRIVATE -mwindows -static-libgcc)
    target_link_libraries(swat3-setup-gui PRIVATE ole32 uuid shell32 advapi32)
  endif()
endif()

add_executable(weapon_bench EXCLUDE_FROM_ALL tools/weapon_bench.c)
target_link_libraries(weapon_bench PRIVATE swat3_sim)

add_executable(sa_bench EXCLUDE_FROM_ALL tools/sa_bench.c)
target_link_libraries(sa_bench PRIVATE swat3_sim)

add_executable(make_relay_annex EXCLUDE_FROM_ALL tools/make_relay_annex.c)
add_executable(make_shared_actors EXCLUDE_FROM_ALL tools/make_shared_actors.c)
add_executable(make_shared_effects EXCLUDE_FROM_ALL tools/make_shared_effects.c)
add_executable(make_shared_map EXCLUDE_FROM_ALL tools/make_shared_map.c)
target_link_libraries(make_shared_effects PRIVATE m)
target_link_libraries(make_shared_actors PRIVATE m)
set(RELAY_ANNEX_DATA "${CMAKE_BINARY_DIR}/relay-annex")
set(RELAY_ANNEX_STAGE "${CMAKE_BINARY_DIR}/relay-annex-stage")
set(SWITCHYARD_STAGE "${CMAKE_BINARY_DIR}/switchyard-stage")
set(COOLING_STAGE "${CMAKE_BINARY_DIR}/cooling-stage")
set(TELEMETRY_STAGE "${CMAKE_BINARY_DIR}/telemetry-stage")
set(FREIGHT_STAGE "${CMAKE_BINARY_DIR}/freight-stage")
set(SIGNAL_STAGE "${CMAKE_BINARY_DIR}/signal-stage")
set(GENERATOR_STAGE "${CMAKE_BINARY_DIR}/generator-stage")
set(EAST_GATE_STAGE "${CMAKE_BINARY_DIR}/east-gate-stage")
set(RELAY_ANNEX_SHARED "${RELAY_ANNEX_DATA}/shared/presentation/v1")
set(RELAY_ANNEX_MAPS "${RELAY_ANNEX_DATA}/shared/maps/v1")
add_custom_target(relay_annex
  COMMAND ${CMAKE_COMMAND} -E make_directory
          "${RELAY_ANNEX_STAGE}/mission" "${RELAY_ANNEX_STAGE}/data"
          "${RELAY_ANNEX_STAGE}/sound" "${RELAY_ANNEX_DATA}/Missions"
          "${SWITCHYARD_STAGE}/mission" "${SWITCHYARD_STAGE}/data"
          "${SWITCHYARD_STAGE}/sound" "${RELAY_ANNEX_DATA}/shared/campaign/v1"
          "${RELAY_ANNEX_STAGE}/briefing" "${SWITCHYARD_STAGE}/briefing"
          "${COOLING_STAGE}/mission" "${COOLING_STAGE}/data"
          "${COOLING_STAGE}/sound" "${COOLING_STAGE}/briefing"
          "${TELEMETRY_STAGE}/mission" "${TELEMETRY_STAGE}/data"
          "${TELEMETRY_STAGE}/sound" "${TELEMETRY_STAGE}/briefing"
          "${FREIGHT_STAGE}/mission" "${FREIGHT_STAGE}/data"
          "${FREIGHT_STAGE}/sound" "${FREIGHT_STAGE}/briefing"
          "${SIGNAL_STAGE}/mission" "${SIGNAL_STAGE}/data"
          "${SIGNAL_STAGE}/sound" "${SIGNAL_STAGE}/briefing"
          "${GENERATOR_STAGE}/mission" "${GENERATOR_STAGE}/data"
          "${GENERATOR_STAGE}/sound" "${GENERATOR_STAGE}/briefing"
          "${EAST_GATE_STAGE}/mission" "${EAST_GATE_STAGE}/data"
          "${EAST_GATE_STAGE}/sound" "${EAST_GATE_STAGE}/briefing"
  COMMAND ${CMAKE_COMMAND} -E make_directory
          "${RELAY_ANNEX_SHARED}/models" "${RELAY_ANNEX_SHARED}/materials"
          "${RELAY_ANNEX_SHARED}/animations" "${RELAY_ANNEX_SHARED}/audio" "${RELAY_ANNEX_SHARED}/gear"
  COMMAND make_shared_actors "${RELAY_ANNEX_SHARED}"
  COMMAND ${CMAKE_COMMAND} -E touch "${RELAY_ANNEX_SHARED}/actors.ready"
  COMMAND ${CMAKE_COMMAND} -E touch "${RELAY_ANNEX_SHARED}/gear.ready"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${RELAY_ANNEX_MAPS}"
  COMMAND make_shared_map "${RELAY_ANNEX_MAPS}"
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/cmake/field-acoustics.dat"
          "${RELAY_ANNEX_MAPS}/acoustics.dat"
  COMMAND make_shared_effects "${RELAY_ANNEX_SHARED}/audio"
  COMMAND ${CMAKE_COMMAND} "-DEMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}"
          "-DVOICE_FALLBACK=$<TARGET_FILE:make_shared_effects>"
          "-DSHARED=${RELAY_ANNEX_SHARED}" "-DMISSION=${RELAY_ANNEX_STAGE}"
          -DNEXT_MISSION=${SWITCHYARD_STAGE} -DCOOLING_MISSION=${COOLING_STAGE}
          -DTELEMETRY_MISSION=${TELEMETRY_STAGE} -DFREIGHT_MISSION=${FREIGHT_STAGE}
          -DSIGNAL_MISSION=${SIGNAL_STAGE} -DGENERATOR_MISSION=${GENERATOR_STAGE}
          -DEAST_GATE_MISSION=${EAST_GATE_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/make_voice.cmake
  COMMAND make_relay_annex "${RELAY_ANNEX_STAGE}/mission/relayannex.scn" "${RELAY_ANNEX_STAGE}/sound"
          relayannex "${RELAY_ANNEX_STAGE}/briefing/relayannex_plan.bmp"
  COMMAND ${CMAKE_COMMAND} -DOUT=${RELAY_ANNEX_DATA} -DSTAGE=${RELAY_ANNEX_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/relay_annex.cmake
  COMMAND make_relay_annex "${SWITCHYARD_STAGE}/mission/switchyard.scn" "${SWITCHYARD_STAGE}/sound" switchyard
          "${SWITCHYARD_STAGE}/briefing/switchyard_plan.bmp"
  COMMAND ${CMAKE_COMMAND} -DOUT=${RELAY_ANNEX_DATA} -DSTAGE=${SWITCHYARD_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/switchyard.cmake
  COMMAND make_relay_annex "${COOLING_STAGE}/mission/cooling.scn" "${COOLING_STAGE}/sound"
          cooling "${COOLING_STAGE}/briefing/cooling_plan.bmp"
  COMMAND ${CMAKE_COMMAND} -DOUT=${RELAY_ANNEX_DATA} -DSTAGE=${COOLING_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/cooling.cmake
  COMMAND make_relay_annex "${TELEMETRY_STAGE}/mission/telemetry.scn" "${TELEMETRY_STAGE}/sound"
          telemetry "${TELEMETRY_STAGE}/briefing/telemetry_plan.bmp"
  COMMAND ${CMAKE_COMMAND} -DOUT=${RELAY_ANNEX_DATA} -DSTAGE=${TELEMETRY_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/telemetry.cmake
  COMMAND make_relay_annex "${FREIGHT_STAGE}/mission/freight.scn" "${FREIGHT_STAGE}/sound"
          freight "${FREIGHT_STAGE}/briefing/freight_plan.bmp"
  COMMAND ${CMAKE_COMMAND} -DOUT=${RELAY_ANNEX_DATA} -DSTAGE=${FREIGHT_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/freight.cmake
  COMMAND make_relay_annex "${SIGNAL_STAGE}/mission/signalvault.scn" "${SIGNAL_STAGE}/sound"
          signalvault "${SIGNAL_STAGE}/briefing/signalvault_plan.bmp"
  COMMAND ${CMAKE_COMMAND} -DOUT=${RELAY_ANNEX_DATA} -DSTAGE=${SIGNAL_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/signal.cmake
  COMMAND make_relay_annex "${GENERATOR_STAGE}/mission/generator.scn" "${GENERATOR_STAGE}/sound"
          generator "${GENERATOR_STAGE}/briefing/generator_plan.bmp"
  COMMAND ${CMAKE_COMMAND} -DOUT=${RELAY_ANNEX_DATA} -DSTAGE=${GENERATOR_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/generator.cmake
  COMMAND make_relay_annex "${EAST_GATE_STAGE}/mission/eastgate.scn" "${EAST_GATE_STAGE}/sound"
          eastgate "${EAST_GATE_STAGE}/briefing/eastgate_plan.bmp"
  COMMAND ${CMAKE_COMMAND} -DOUT=${RELAY_ANNEX_DATA} -DSTAGE=${EAST_GATE_STAGE}
          -P ${CMAKE_SOURCE_DIR}/cmake/east_gate.cmake
  COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/cmake/field-campaign.txt"
          "${RELAY_ANNEX_DATA}/shared/campaign/v1/order.txt"
  DEPENDS make_relay_annex make_shared_actors make_shared_effects make_shared_map
  VERBATIM)

set(FIELD_PACKS "${CMAKE_BINARY_DIR}/field-packs")
add_custom_target(field_packs
  COMMAND ${CMAKE_COMMAND} "-DDATA=${RELAY_ANNEX_DATA}" "-DROOT=${FIELD_PACKS}"
          -P ${CMAKE_SOURCE_DIR}/cmake/field-packs.cmake
  DEPENDS relay_annex
  VERBATIM)

enable_testing()
add_subdirectory(tests)

add_custom_target(check-clean
  COMMAND /bin/sh ${CMAKE_SOURCE_DIR}/tools/check-clean.sh ${CMAKE_SOURCE_DIR}
  USES_TERMINAL)
add_custom_target(perf-check
  COMMAND ${CMAKE_CTEST_COMMAND} --test-dir ${CMAKE_BINARY_DIR} -L perf --output-on-failure
  USES_TERMINAL)
