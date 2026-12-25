# SPDX-License-Identifier: GPL-3.0-or-later
# swat3port build: C11, CMake + Ninja, family warn level.
# The src/ tree mirrors ARCHITECTURE.md 1:1 — one static lib per component.
cmake_minimum_required(VERSION 3.20)
project(swat3port VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(APPLE)
  # The macOS SDK hides interfaces such as mkdtemp in strict POSIX mode.
  add_compile_definitions(_DARWIN_C_SOURCE)
  # Match Linux replay rounding on multiply-add expressions.
  add_compile_options(-ffp-contract=off)
endif()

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
set(SWAT3_USE_LIBAV FALSE)
if(SWAT3_WITH_LIBAV AND NOT CMAKE_CROSSCOMPILING)
  include(CheckIncludeFile)
  check_include_file("dlfcn.h" SWAT3_HAVE_DLFCN_H)
  check_include_file("libavformat/avformat.h" SWAT3_HAVE_AVFORMAT_H)
  check_include_file("libavcodec/avcodec.h" SWAT3_HAVE_AVCODEC_H)
  check_include_file("libavutil/avutil.h" SWAT3_HAVE_AVUTIL_H)
  if(SWAT3_HAVE_DLFCN_H AND SWAT3_HAVE_AVFORMAT_H AND SWAT3_HAVE_AVCODEC_H AND SWAT3_HAVE_AVUTIL_H)
    set(SWAT3_USE_LIBAV TRUE)
  endif()
endif()

set(SWAT3_COMPONENTS core vfs fmt render sim ai sa ui input net platform)

foreach(comp IN LISTS SWAT3_COMPONENTS)
  add_library(swat3_${comp} STATIC src/${comp}/${comp}.c)
  target_include_directories(swat3_${comp} PUBLIC src)
endforeach()

target_sources(swat3_core PRIVATE
  src/core/log.c src/core/settings.c src/core/loop.c src/core/replay.c src/core/movie.c)
if(SWAT3_USE_LIBAV)
  target_compile_definitions(swat3_core PRIVATE SWAT3_HAVE_LIBAV_HEADERS=1)
  target_link_libraries(swat3_core PRIVATE ${CMAKE_DL_LIBS})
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
target_sources(swat3_sim PRIVATE src/sim/campaign.c src/sim/objectives.c src/sim/text.c src/sim/movescript.c src/sim/weapons.c src/sim/ballistics.c src/sim/items.c src/sim/roster.c src/sim/swat4_equip.c src/sim/tactical_hud.c src/sim/char_anim.c src/sim/mp.c src/sim/world_entities.c src/sim/physics_fx.c)
target_sources(swat3_ai PRIVATE src/ai/tactical_graph.c)
target_link_libraries(swat3_ai PUBLIC swat3_sa swat3_fmt m)
target_sources(swat3_ui PRIVATE src/ui/career.c src/ui/console.c)
target_link_libraries(swat3_ui PUBLIC swat3_sim swat3_net swat3_render swat3_core m)
target_link_libraries(swat3_ui PRIVATE PkgConfig::SDL2)
target_sources(swat3_net PRIVATE src/net/voip.c)
target_link_libraries(swat3_net PUBLIC swat3_input swat3_core)
target_link_libraries(swat3_audio PRIVATE swat3_net)

target_sources(swat3_input PRIVATE src/input/assist.c)
target_link_libraries(swat3_input PRIVATE PkgConfig::SDL2 swat3_core m)

add_executable(swat3port src/main.c)
target_link_libraries(swat3port PRIVATE
  swat3_ui swat3_sim swat3_ai swat3_sa swat3_audio swat3_net
  swat3_platform swat3_core swat3_render swat3_fmt swat3_vfs swat3_input m)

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
