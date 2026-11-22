# SPDX-License-Identifier: GPL-3.0-or-later
# Produces original mono PCM and matching captions from authored cue lists.
# The speech tool runs on the build host. The game only reads WAV and DAT.
find_program(FFMPEG NAMES ffmpeg)
if(FFMPEG AND NOT FORCE_VOICE_FALLBACK)
  execute_process(COMMAND "${FFMPEG}" -hide_banner -filters
                  OUTPUT_VARIABLE filters ERROR_QUIET)
endif()
if(NOT FORCE_VOICE_FALLBACK)
  find_program(SAY NAMES say)
endif()
if(NOT filters MATCHES "[ \t]flite[ \t]" AND NOT SAY AND
   NOT (VOICE_FALLBACK AND EXISTS "${VOICE_FALLBACK}"))
  message(FATAL_ERROR "Voice asset generation needs FFmpeg with libflite, macOS say, or VOICE_FALLBACK.")
endif()

file(MAKE_DIRECTORY "${SHARED}/audio" "${MISSION}/sound" "${MISSION}/data")
set(line_path "${MISSION}/voice-line.txt")
function(generate_voice manifest table waves)
  file(STRINGS "${manifest}" lines ENCODING UTF-8)
  set(output "")
  foreach(line IN LISTS lines)
    if(NOT line MATCHES "^([a-zA-Z0-9_]+)[|]([a-zA-Z0-9_]+)[|]([a-zA-Z0-9_]+)[|]([A-Z0-9_]+)[|]([a-z]+)[|]([^|]+)$")
      message(FATAL_ERROR "Invalid voice cue: ${line}")
    endif()
    set(noun "${CMAKE_MATCH_1}")
    set(variant "${CMAKE_MATCH_2}")
    set(verb "${CMAKE_MATCH_3}")
    set(stem "${CMAKE_MATCH_4}")
    set(voice "${CMAKE_MATCH_5}")
    set(words "${CMAKE_MATCH_6}")
    string(LENGTH "${stem}" length)
    if(NOT length EQUAL 8 OR words MATCHES "\"")
      message(FATAL_ERROR "Invalid voice filename or caption: ${line}")
    endif()
    set(wav "${waves}/${stem}001.wav")
    if(filters MATCHES "[ \t]flite[ \t]")
      file(WRITE "${line_path}" "${words}\n")
      execute_process(
        COMMAND "${FFMPEG}" -nostdin -v error -y -f lavfi
                -i "flite=textfile=voice-line.txt:voice=${voice}"
                -af "highpass=f=230,lowpass=f=3200,volume=2,alimiter=limit=0.82:level=0:latency=1"
                -ar 22050 -ac 1 -c:a pcm_s16le "${wav}"
        WORKING_DIRECTORY "${MISSION}" COMMAND_ERROR_IS_FATAL ANY)
    elseif(SAY)
      set(words_per_minute 175)
      if(voice STREQUAL "awb")
        set(words_per_minute 162)
      endif()
      execute_process(
        COMMAND "${SAY}" -v Samantha -r "${words_per_minute}"
                --data-format=LEI16@22050 -o "${wav}" "${words}"
        COMMAND_ERROR_IS_FATAL ANY)
    else()
      execute_process(
        COMMAND ${EMULATOR} "${VOICE_FALLBACK}" --voice "${wav}" "${voice}" "${words}"
        COMMAND_ERROR_IS_FATAL ANY)
    endif()
    string(APPEND output "${noun} ${variant}\n  ${verb}\n   ${stem}.001 \"${words}\"\n")
  endforeach()
  file(WRITE "${table}" "${output}")
endfunction()

generate_voice("${CMAKE_CURRENT_LIST_DIR}/shared-voice.cues"
               "${SHARED}/audio/dialog.dat" "${SHARED}/audio")
generate_voice("${CMAKE_CURRENT_LIST_DIR}/relay-annex-voice.cues"
               "${MISSION}/data/missiondialog.dat" "${MISSION}/sound")
if(DEFINED NEXT_MISSION)
  file(MAKE_DIRECTORY "${NEXT_MISSION}/data" "${NEXT_MISSION}/sound")
  generate_voice("${CMAKE_CURRENT_LIST_DIR}/switchyard-voice.cues"
                 "${NEXT_MISSION}/data/missiondialog.dat" "${NEXT_MISSION}/sound")
endif()
if(DEFINED COOLING_MISSION)
  generate_voice("${CMAKE_CURRENT_LIST_DIR}/cooling-voice.cues"
                 "${COOLING_MISSION}/data/missiondialog.dat" "${COOLING_MISSION}/sound")
endif()
if(DEFINED TELEMETRY_MISSION)
  generate_voice("${CMAKE_CURRENT_LIST_DIR}/telemetry-voice.cues"
                 "${TELEMETRY_MISSION}/data/missiondialog.dat" "${TELEMETRY_MISSION}/sound")
endif()
if(DEFINED FREIGHT_MISSION)
  generate_voice("${CMAKE_CURRENT_LIST_DIR}/freight-voice.cues"
                 "${FREIGHT_MISSION}/data/missiondialog.dat" "${FREIGHT_MISSION}/sound")
endif()
if(DEFINED SIGNAL_MISSION)
  generate_voice("${CMAKE_CURRENT_LIST_DIR}/signal-voice.cues"
                 "${SIGNAL_MISSION}/data/missiondialog.dat" "${SIGNAL_MISSION}/sound")
endif()
if(DEFINED GENERATOR_MISSION)
  generate_voice("${CMAKE_CURRENT_LIST_DIR}/generator-voice.cues"
                 "${GENERATOR_MISSION}/data/missiondialog.dat" "${GENERATOR_MISSION}/sound")
endif()
if(DEFINED EAST_GATE_MISSION)
  generate_voice("${CMAKE_CURRENT_LIST_DIR}/east-gate-voice.cues"
                 "${EAST_GATE_MISSION}/data/missiondialog.dat" "${EAST_GATE_MISSION}/sound")
endif()
file(REMOVE "${line_path}")
