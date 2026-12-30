# SPDX-License-Identifier: GPL-3.0-or-later
# ctest harness (L0-1). Plain C11 tests, no framework: the CHECK macro returns
# nonzero on first failure (NDEBUG-safe, unlike assert()).
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/test-tmp")
add_executable(test_components test_components.c)
target_include_directories(test_components PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_components PRIVATE
  swat3_core swat3_vfs swat3_fmt swat3_render swat3_sim swat3_ai swat3_sa
  swat3_ui swat3_input swat3_net swat3_platform)
add_test(NAME components COMMAND test_components)

# L0-2: settings INI reader + fixed-tick accumulator. argv[1] = shipped ini.
add_executable(test_platform test_platform.c)
target_include_directories(test_platform PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_platform PRIVATE swat3_platform swat3_core m)
add_test(NAME platform
  COMMAND test_platform ${CMAKE_SOURCE_DIR}/config/defaults/settings.ini)

# L0-2 E2E smoke: window + loop headless via SDL dummy drivers, 3 ticks exit.
add_test(NAME platform_e2e_smoke COMMAND swat3port --ticks 3)
set_tests_properties(platform_e2e_smoke PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

# L0-3 gate (MASTER-PLAN §8): test-pattern scene renders via BOTH present
# paths (GLES2 + software rasterizer) at 640x480 and 800x600. Part 1 runs
# the pure software rasterizer with no SDL video; part 2 drives both
# backends through SDL — offscreen video driver gives the opengles2 path a
# real EGL context headless (llvmpipe), dummy has none (AUTO->soft there).
add_executable(test_render test_render.c)
target_include_directories(test_render PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_render PRIVATE
  swat3_render swat3_core PkgConfig::SDL2)
add_test(NAME render COMMAND test_render)
# LSan stays enabled, including in the two GL tests. Exempt only the exit
# scan: destroying SDL renderers/windows makes Mesa/llvmpipe caches unreachable.
# Both tests free ALL engine allocations (including wrappers) and explicitly
# check before destroying ANY SDL renderer/window. Only the SDL/Mesa present
# layer survives that check. ASAN_OPTIONS=detect_leaks=0 disables explicit
# checks too, so use LSAN_OPTIONS=leak_check_at_exit=0 for the exit exemption.
if(APPLE)
  set(SWAT3_TEST_VIDEO cocoa)
  set(SWAT3_TEST_RENDERER auto)
  set(SWAT3_RENDER_E2E_TEST render_e2e_metal)
else()
  set(SWAT3_TEST_VIDEO offscreen)
  set(SWAT3_TEST_RENDERER gles2)
  set(SWAT3_RENDER_E2E_TEST render_e2e_gles2)
endif()
add_test(NAME ${SWAT3_RENDER_E2E_TEST}
  COMMAND swat3port --ticks 2 --render ${SWAT3_TEST_RENDERER} --lsan-check
          --settings ${CMAKE_SOURCE_DIR}/config/defaults/settings.ini)
set_tests_properties(render ${SWAT3_RENDER_E2E_TEST} PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=${SWAT3_TEST_VIDEO};SDL_AUDIODRIVER=dummy;$<$<BOOL:${SWAT3_SANITIZE}>:ASAN_OPTIONS=detect_leaks=1;LSAN_OPTIONS=leak_check_at_exit=0>")

# L0-4 gate (MASTER-PLAN §4.1): input mapping tables (every gameplay action
# reachable on the pad), mouse/KB + controller paths, and the aim-assist
# acceptance skeleton: assist OFF ⇒ view deltas bit-identical to the mouse
# path; assist ON ⇒ same final pose is manually reachable and the hit test
# depends only on the pose (comfort, never outcomes). Scripted input via
# synthetic SDL events — no real devices needed (headless).
add_executable(test_input test_input.c)
target_include_directories(test_input PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_input PRIVATE
  swat3_input swat3_core PkgConfig::SDL2)
add_test(NAME input COMMAND test_input)
set_tests_properties(input PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

# L0-5 gate (D-009, BACKLOG "determinism CI test"): same input sequence =>
# identical state hash (replay). Unit level: a scripted synthetic-input
# recording through the real input layer, hashed per tick by core/replay
# (FNV-1a/64 over canonical field bytes) — equality across independent
# runs, sensitivity to a one-count input change and to tick bucketing, the
# tick-clock replay (same frame-dt rhythm => same tick stream), and FNV
# known-answer vectors guarding the primitive itself.
add_executable(test_replay test_replay.c)
target_include_directories(test_replay PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_replay PRIVATE
  swat3_input swat3_core PkgConfig::SDL2)
add_test(NAME replay COMMAND test_replay)
set_tests_properties(replay PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

# L0-5 engine level: --replay N drives a fixed synthetic script through the
# full platform loop TWICE (fresh input layer + tick clock per run) and
# exits nonzero on state-hash divergence. Doubles as the L0-6 board smoke
# (same command on the VIM1S, dummy driver or KMSDRM).
add_test(NAME replay_e2e
  COMMAND swat3port --replay 24 --settings ${CMAKE_SOURCE_DIR}/config/defaults/settings.ini)
set_tests_properties(replay_e2e PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

# Family rule (AGENTS.md rule 4): C11 only — no C++ sources under src/ or tests/.
add_test(NAME no_cxx
  COMMAND ${CMAKE_COMMAND} -DSWAT3_ROOT=${CMAKE_SOURCE_DIR}
          -P ${CMAKE_SOURCE_DIR}/cmake/no_cxx.cmake)

# Clean-room scan (AGENTS.md rule 1) as part of every ctest run, label "clean".
add_test(NAME check_clean
  COMMAND /bin/sh ${CMAKE_SOURCE_DIR}/tools/check-clean.sh ${CMAKE_SOURCE_DIR})
set_tests_properties(check_clean PROPERTIES LABELS "clean")

# perf-check anchor (label "perf", MASTER-PLAN §7): the VIM1S budget table must
# stay documented; real budget measurements attach to this label from L2 on.
add_test(NAME perf_budgets_documented
  COMMAND ${CMAKE_COMMAND} -DSWAT3_ROOT=${CMAKE_SOURCE_DIR}
          -P ${CMAKE_SOURCE_DIR}/cmake/perf_budgets.cmake)
set_tests_properties(perf_budgets_documented PROPERTIES LABELS "perf")

# L1 gate: VFS + clean-room format readers (.res/.zip, .dat/.sse, .bmp/.tga, .scn, .gsm, .cmp).
add_executable(test_vfs_fmt test_vfs_fmt.c)
target_include_directories(test_vfs_fmt PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_vfs_fmt PRIVATE swat3_vfs swat3_fmt swat3_core m)
add_test(NAME vfs_fmt COMMAND test_vfs_fmt)
add_executable(test_mission_fmt test_mission_fmt.c)
target_link_libraries(test_mission_fmt PRIVATE swat3_fmt swat3_vfs)
add_test(NAME mission_fmt COMMAND test_mission_fmt)
add_test(NAME mission_fmt_owner COMMAND test_mission_fmt --owner)
set_tests_properties(mission_fmt_owner PROPERTIES SKIP_RETURN_CODE 77)
add_executable(test_tactical_fmt test_tactical_fmt.c)
target_link_libraries(test_tactical_fmt PRIVATE swat3_render swat3_fmt swat3_vfs)
add_test(NAME tactical_fmt COMMAND test_tactical_fmt)
add_test(NAME tactical_fmt_owner COMMAND test_tactical_fmt --owner)
set_tests_properties(tactical_fmt_owner PROPERTIES SKIP_RETURN_CODE 77)
add_executable(test_shell_fmt test_shell_fmt.c)
target_link_libraries(test_shell_fmt PRIVATE swat3_sim swat3_fmt swat3_vfs)
add_test(NAME shell_fmt COMMAND test_shell_fmt)
add_test(NAME shell_fmt_owner COMMAND test_shell_fmt --owner "${CMAKE_SOURCE_DIR}/docs")
set_tests_properties(shell_fmt_owner PROPERTIES SKIP_RETURN_CODE 77)

add_executable(test_install test_install.c)
target_compile_definitions(test_install PRIVATE SWAT3_ROOT_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME install COMMAND test_install)

add_executable(test_gameplay test_gameplay.c)
target_include_directories(test_gameplay PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_gameplay PRIVATE swat3_ui swat3_sim swat3_ai swat3_sa swat3_audio swat3_net swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME gameplay COMMAND test_gameplay)
set_tests_properties(gameplay PROPERTIES LABELS "perf")
add_test(NAME gameplay_net COMMAND test_gameplay --net)
set_tests_properties(gameplay_net PROPERTIES LABELS "network")

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(test_png test_png.c)
  target_link_libraries(test_png PRIVATE swat3_render)
  target_link_options(test_png PRIVATE -Wl,--wrap=malloc)
  add_test(NAME png_failure COMMAND test_png)
  set_tests_properties(png_failure PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
endif()

add_executable(test_audio test_audio.c)
target_link_libraries(test_audio PRIVATE swat3_audio PkgConfig::SDL2)
add_test(NAME audio COMMAND test_audio)
set_tests_properties(audio PROPERTIES
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

# Owner-data coverage: explicit skip when no install is supplied; never bundles assets.
add_executable(test_raster_missions test_raster_missions.c)
target_link_libraries(test_raster_missions PRIVATE swat3_sim swat3_render)
add_test(NAME raster_missions COMMAND test_raster_missions)
set_tests_properties(raster_missions PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600)

add_executable(test_characters test_characters.c)
target_link_libraries(test_characters PRIVATE swat3_ui)
add_test(NAME characters COMMAND test_characters)
set_tests_properties(characters PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60
  ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_weapons test_weapons.c)
target_link_libraries(test_weapons PRIVATE swat3_sim)
add_test(NAME weapons COMMAND test_weapons)
set_tests_properties(weapons PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME weapons_owner COMMAND test_weapons --owner)
set_tests_properties(weapons_owner PROPERTIES SKIP_RETURN_CODE 77)

add_executable(test_ballistics_items test_ballistics_items.c)
target_include_directories(test_ballistics_items PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_ballistics_items PRIVATE
  swat3_ui swat3_sim swat3_ai swat3_sa swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME ballistics_items COMMAND test_ballistics_items)
set_tests_properties(ballistics_items PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME ballistics_items_owner COMMAND test_ballistics_items --owner)
set_tests_properties(ballistics_items_owner PROPERTIES SKIP_RETURN_CODE 77)

add_executable(test_roster_camo test_roster_camo.c)
target_include_directories(test_roster_camo PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_roster_camo PRIVATE
  swat3_ui swat3_sim swat3_ai swat3_sa swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME roster_camo COMMAND test_roster_camo)
set_tests_properties(roster_camo PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME roster_camo_owner COMMAND test_roster_camo --owner)
set_tests_properties(roster_camo_owner PROPERTIES SKIP_RETURN_CODE 77)

add_executable(test_spawning_special test_spawning_special.c)
target_include_directories(test_spawning_special PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_spawning_special PRIVATE
  swat3_ui swat3_sim swat3_ai swat3_sa swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME spawning_special COMMAND test_spawning_special)
set_tests_properties(spawning_special PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME spawning_special_owner COMMAND test_spawning_special --owner)
set_tests_properties(spawning_special_owner PROPERTIES SKIP_RETURN_CODE 77)

# Detect the developer's private install; CI without assets still reports skips.
set(SWAT3_TEST_GAMEDATA "$ENV{SWAT3_TEST_GAMEDATA}" CACHE PATH "Private GOG install for integration tests")
if(NOT SWAT3_TEST_GAMEDATA AND EXISTS "$ENV{HOME}/.local/share/swat3port/gamedata/Swatdata.res")
  set(SWAT3_TEST_GAMEDATA "$ENV{HOME}/.local/share/swat3port/gamedata")
endif()
if(SWAT3_TEST_GAMEDATA)
  set_tests_properties(audio PROPERTIES
    ENVIRONMENT "SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
  set_tests_properties(raster_missions characters mission_fmt_owner shell_fmt_owner tactical_fmt_owner weapons_owner ballistics_items_owner roster_camo_owner spawning_special_owner PROPERTIES
    ENVIRONMENT "SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
endif()

# Synthetic Spatial Awareness regression tests run without installed game data.
add_executable(test_spatial_awareness test_spatial_awareness.c)
target_link_libraries(test_spatial_awareness PRIVATE swat3_sim)
add_test(NAME spatial_awareness COMMAND test_spatial_awareness)

add_executable(test_spatial_missions test_spatial_missions.c)
target_link_libraries(test_spatial_missions PRIVATE swat3_sim swat3_audio)
add_test(NAME spatial_missions_owner COMMAND test_spatial_missions)
set_tests_properties(spatial_missions_owner PROPERTIES SKIP_RETURN_CODE 77
  ENVIRONMENT "SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA}")

add_executable(test_relay_annex test_relay_annex.c)
target_link_libraries(test_relay_annex PRIVATE swat3_ui swat3_audio PkgConfig::SDL2)
add_dependencies(test_relay_annex field_packs)
add_test(NAME relay_annex_playthrough COMMAND test_relay_annex "${RELAY_ANNEX_DATA}")
add_test(NAME field_packs_playthrough
         COMMAND test_relay_annex "${FIELD_PACKS}/RelayRecovery" "${FIELD_PACKS}/ServiceCorridor")

add_dependencies(test_relay_annex sa_bench)
add_test(NAME field_packs_benchmark
  COMMAND "${CMAKE_COMMAND}" "-DBENCH=$<TARGET_FILE:sa_bench>"
          "-DEMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}"
          "-DBASE=${FIELD_PACKS}/RelayRecovery" "-DPACK=${FIELD_PACKS}/ServiceCorridor"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/field_packs_benchmark.cmake")

add_executable(test_career test_career.c)
target_link_libraries(test_career PRIVATE swat3_ui)
add_test(NAME career_progress COMMAND test_career)

add_test(NAME profile_e2e
  COMMAND "${CMAKE_COMMAND}" "-DENGINE=$<TARGET_FILE:swat3port>" "-DEMULATOR=${CMAKE_CROSSCOMPILING_EMULATOR}" "-DDATA=${RELAY_ANNEX_DATA}"
          "-DSETTINGS=${CMAKE_CURRENT_BINARY_DIR}/profile-settings.ini"
          -P "${CMAKE_CURRENT_SOURCE_DIR}/profile_e2e.cmake")
set_tests_properties(profile_e2e PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

# Optional ES3 world target, including CPU overlays and scene replacement.
add_executable(test_gpu_world test_gpu_world.c)
target_include_directories(test_gpu_world PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_gpu_world PRIVATE swat3_render swat3_core)
add_test(NAME gpu_world COMMAND test_gpu_world)
set_tests_properties(gpu_world PROPERTIES SKIP_RETURN_CODE 77)

add_executable(test_combined_career test_combined_career.c)
target_link_libraries(test_combined_career PRIVATE swat3_ui PkgConfig::SDL2)
add_dependencies(test_combined_career field_packs)
add_test(NAME combined_career_owner COMMAND test_combined_career
  "${FIELD_PACKS}/RelayRecovery" "${FIELD_PACKS}/ServiceCorridor")
set_tests_properties(combined_career_owner PROPERTIES SKIP_RETURN_CODE 77
  ENVIRONMENT "SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA}" TIMEOUT 600)

set(SWAT4_TEST_GAMEDATA "$ENV{SWAT4_TEST_GAMEDATA}" CACHE PATH "Private GOG SWAT 4 Gold install")
if(NOT SWAT4_TEST_GAMEDATA AND EXISTS "/srv/storage/games/swat4-gold/Content/System/SwatMissions.ini")
  set(SWAT4_TEST_GAMEDATA "/srv/storage/games/swat4-gold")
endif()
add_executable(test_swat4_fmt test_swat4_fmt.c)
target_include_directories(test_swat4_fmt PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_swat4_fmt PRIVATE swat3_fmt m)
add_test(NAME swat4_fmt COMMAND test_swat4_fmt)
set_tests_properties(swat4_fmt PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME swat4_fmt_owner COMMAND test_swat4_fmt --owner)
set_tests_properties(swat4_fmt_owner PROPERTIES SKIP_RETURN_CODE 77
  ENVIRONMENT "SWAT4_TEST_GAMEDATA=${SWAT4_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_swat4_s4m test_swat4_s4m.c)
target_include_directories(test_swat4_s4m PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_swat4_s4m PRIVATE swat3_render swat3_sa swat3_fmt swat3_vfs swat3_core PkgConfig::SDL2 m)
add_test(NAME swat4_s4m COMMAND test_swat4_s4m)
set_tests_properties(swat4_s4m PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME swat4_s4m_owner COMMAND test_swat4_s4m --owner)
set_tests_properties(swat4_s4m_owner PROPERTIES SKIP_RETURN_CODE 77
  ENVIRONMENT "SWAT4_TEST_GAMEDATA=${SWAT4_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_swat4_equip test_swat4_equip.c)
target_include_directories(test_swat4_equip PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_swat4_equip PRIVATE swat3_sim m)
add_test(NAME swat4_equip COMMAND test_swat4_equip)
set_tests_properties(swat4_equip PROPERTIES ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME swat4_equip_owner COMMAND test_swat4_equip --owner)
set_tests_properties(swat4_equip_owner PROPERTIES SKIP_RETURN_CODE 77
  ENVIRONMENT "SWAT4_TEST_GAMEDATA=${SWAT4_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_swat4_sim test_swat4_sim.c)
target_include_directories(test_swat4_sim PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_swat4_sim PRIVATE swat3_ui swat3_audio PkgConfig::SDL2 m)
add_dependencies(test_swat4_sim field_packs)
add_test(NAME swat4_sim COMMAND test_swat4_sim)
set_tests_properties(swat4_sim PROPERTIES
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME swat4_sim_owner COMMAND test_swat4_sim --owner
  "${FIELD_PACKS}/RelayRecovery" "${FIELD_PACKS}/ServiceCorridor")
set_tests_properties(swat4_sim_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 600
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};SWAT4_TEST_GAMEDATA=${SWAT4_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_mods test_mods.c)
target_include_directories(test_mods PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mods PRIVATE swat3_ui swat3_audio PkgConfig::SDL2 m)
add_test(NAME mods COMMAND test_mods)
set_tests_properties(mods PROPERTIES
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME mods_owner COMMAND test_mods --owner)
set_tests_properties(mods_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_options_keymap test_options_keymap.c)
target_include_directories(test_options_keymap PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_options_keymap PRIVATE swat3_ui swat3_audio PkgConfig::SDL2 m)
add_test(NAME options_keymap COMMAND test_options_keymap)
set_tests_properties(options_keymap PROPERTIES
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME options_keymap_owner COMMAND test_options_keymap --owner)
set_tests_properties(options_keymap_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_tactical_hud test_tactical_hud.c)
target_include_directories(test_tactical_hud PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_tactical_hud PRIVATE swat3_ui swat3_audio PkgConfig::SDL2 m)
add_test(NAME tactical_hud COMMAND test_tactical_hud)
set_tests_properties(tactical_hud PROPERTIES
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME tactical_hud_owner COMMAND test_tactical_hud --owner)
set_tests_properties(tactical_hud_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_con_trace test_con_trace.c)
target_include_directories(test_con_trace PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_con_trace PRIVATE swat3_ui swat3_audio PkgConfig::SDL2 m)
add_test(NAME con_trace COMMAND test_con_trace)
set_tests_properties(con_trace PROPERTIES
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME con_trace_owner COMMAND test_con_trace --owner)
set_tests_properties(con_trace_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_bitmap_fonts test_bitmap_fonts.c)
target_include_directories(test_bitmap_fonts PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_bitmap_fonts PRIVATE swat3_fmt swat3_vfs swat3_core m)
add_test(NAME bitmap_fonts COMMAND test_bitmap_fonts)
set_tests_properties(bitmap_fonts PROPERTIES
  ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME bitmap_fonts_owner COMMAND test_bitmap_fonts --owner)
set_tests_properties(bitmap_fonts_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_command_tree test_command_tree.c)
target_include_directories(test_command_tree PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_command_tree PRIVATE swat3_ui swat3_audio PkgConfig::SDL2 m)
add_test(NAME command_tree COMMAND test_command_tree)
set_tests_properties(command_tree PROPERTIES
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME command_tree_owner COMMAND test_command_tree --owner)
set_tests_properties(command_tree_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp;HOME=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_ai_behaviors test_ai_behaviors.c)
target_include_directories(test_ai_behaviors PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_ai_behaviors PRIVATE swat3_sim swat3_ai swat3_sa swat3_vfs swat3_fmt swat3_core m)
add_test(NAME ai_behaviors COMMAND test_ai_behaviors)
set_tests_properties(ai_behaviors PROPERTIES
  ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME ai_behaviors_owner COMMAND test_ai_behaviors --owner)
set_tests_properties(ai_behaviors_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_char_anims test_char_anims.c)
target_include_directories(test_char_anims PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_char_anims PRIVATE
  swat3_ui swat3_sim swat3_ai swat3_sa swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME char_anims COMMAND test_char_anims)
set_tests_properties(char_anims PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME char_anims_owner COMMAND test_char_anims --owner)
set_tests_properties(char_anims_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_audio_parity test_audio_parity.c)
target_include_directories(test_audio_parity PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_audio_parity PRIVATE swat3_audio swat3_sim swat3_sa swat3_vfs swat3_fmt swat3_core PkgConfig::SDL2 m)
add_test(NAME audio_parity COMMAND test_audio_parity)
set_tests_properties(audio_parity PROPERTIES
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME audio_parity_owner COMMAND test_audio_parity --owner)
set_tests_properties(audio_parity_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_vfx_lighting test_vfx_lighting.c)
target_include_directories(test_vfx_lighting PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_vfx_lighting PRIVATE
  swat3_ui swat3_sim swat3_ai swat3_sa swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME vfx_lighting COMMAND test_vfx_lighting)
set_tests_properties(vfx_lighting PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME vfx_lighting_owner COMMAND test_vfx_lighting --owner)
set_tests_properties(vfx_lighting_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_mp_parity test_mp_parity.c)
target_include_directories(test_mp_parity PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_mp_parity PRIVATE
  swat3_ui swat3_sim swat3_ai swat3_sa swat3_net swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME mp_parity COMMAND test_mp_parity)
set_tests_properties(mp_parity PROPERTIES TIMEOUT 120
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME mp_parity_owner COMMAND test_mp_parity --owner)
set_tests_properties(mp_parity_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_wave11_parity test_wave11_parity.c)
target_include_directories(test_wave11_parity PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_wave11_parity PRIVATE
  swat3_ui swat3_audio swat3_sim swat3_ai swat3_sa swat3_net swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME wave11_parity COMMAND test_wave11_parity)
set_tests_properties(wave11_parity PROPERTIES TIMEOUT 120
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
add_test(NAME wave11_parity_owner COMMAND test_wave11_parity --owner)
set_tests_properties(wave11_parity_owner PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SWAT3_TEST_GAMEDATA=${SWAT3_TEST_GAMEDATA};TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

add_executable(test_world_entities test_world_entities.c)
target_include_directories(test_world_entities PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_world_entities PRIVATE
  swat3_sim swat3_ai swat3_sa swat3_render swat3_fmt swat3_vfs swat3_core m)
add_test(NAME world_entities COMMAND test_world_entities)

add_executable(test_physics_fx test_physics_fx.c)
target_link_libraries(test_physics_fx PRIVATE
  swat3_sim swat3_ai swat3_sa swat3_render swat3_fmt swat3_vfs swat3_core m)
add_test(NAME physics_fx COMMAND test_physics_fx)

add_executable(test_swat4_tactics test_swat4_tactics.c)
target_include_directories(test_swat4_tactics PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_swat4_tactics PRIVATE
  swat3_ui swat3_audio swat3_sim swat3_ai swat3_sa swat3_net swat3_render swat3_fmt swat3_vfs swat3_input swat3_core PkgConfig::SDL2 m)
add_test(NAME swat4_tactics COMMAND test_swat4_tactics)
set_tests_properties(swat4_tactics PROPERTIES
  ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy")

add_executable(test_ai_tactics test_ai_tactics.c)
target_include_directories(test_ai_tactics PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_ai_tactics PRIVATE
  swat3_sim swat3_ai swat3_sa swat3_render swat3_fmt swat3_vfs swat3_core m)
add_test(NAME ai_tactics COMMAND test_ai_tactics)

if(SWAT3_BUILD_INSTALLER)
  add_executable(test_setup_gui test_setup_gui.c)
  add_test(NAME setup_gui COMMAND test_setup_gui $<TARGET_FILE:swat3-setup-gui>)
  set_tests_properties(setup_gui PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "TMPDIR=/srv/storage/tmp")
endif()
