# SPDX-License-Identifier: GPL-3.0-or-later
file(WRITE "${SETTINGS}" "[video]\nwidth=800\nheight=450\nfullscreen=0\n")
execute_process(
  COMMAND ${EMULATOR} "${ENGINE}" --profile --world-percent 40 --settings "${SETTINGS}" --render soft --replay 24 --mission relayannex --gamedata "${DATA}"
  RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "Profile run failed: ${stdout}\n${stderr}")
endif()
foreach(expected IN ITEMS "24 ticks: .* MATCH" "sim_calls=48" "presented=[1-9][0-9]*"
                          "gameplay_intervals=[1-9][0-9]*" "gameplay_max_gap_ms=[1-9][0-9]*"
                          "gameplay_skipped_ticks=[0-9]+"
                          "gameplay_cpu_cores=[0-9]+[.][0-9]+" "process_peak_rss_kib=[1-9][0-9]*"
                          "audio_callbacks=[1-9][0-9]*" "renderer=soft" "video=dummy" "world=320x180 output=800x450")
  if(NOT stderr MATCHES "${expected}")
    message(FATAL_ERROR "Missing profile evidence ${expected}:\n${stderr}")
  endif()
endforeach()
string(REGEX MATCH "presented=([0-9]+)" matched "${stderr}")
math(EXPR expected_intervals "${CMAKE_MATCH_1} - 2")
string(REGEX MATCH "gameplay_intervals=([0-9]+)" matched "${stderr}")
if(NOT CMAKE_MATCH_1 EQUAL expected_intervals)
  message(FATAL_ERROR "Expected frame intervals within both replay passes:\n${stderr}")
endif()
string(REGEX MATCH "run1=([0-9a-f]+) run2=[0-9a-f]+ MATCH" match "${stderr}")
set(scaled_digest "${CMAKE_MATCH_1}")
execute_process(
  COMMAND ${EMULATOR} "${ENGINE}" --profile --world-percent 40 --world-full --settings "${SETTINGS}"
          --render soft --replay 24 --mission relayannex --gamedata "${DATA}"
  RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0 OR NOT stderr MATCHES "world=800x450 output=800x450" OR
   NOT stderr MATCHES "run1=${scaled_digest} run2=${scaled_digest} MATCH")
  message(FATAL_ERROR "Full-resolution override or replay comparison failed:\n${stdout}\n${stderr}")
endif()
