# SPDX-License-Identifier: GPL-3.0-or-later
execute_process(
  COMMAND ${EMULATOR} "${BENCH}" "${BASE}" --mission-pack "${PACK}"
  RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 0)
  message(FATAL_ERROR "Campaign benchmark failed: ${stdout}\n${stderr}")
endif()
foreach(case IN ITEMS "relayannex entry 0" "switchyard entry 0" "cooling entry 0"
                      "telemetry entry 0" "freight entry 0" "signalvault entry 0"
                      "signalvault entry 1" "generator entry 0" "eastgate entry 0")
  if(NOT stdout MATCHES "${case}: load [0-9.]+ ms, [1-9][0-9]* queries/tick, initial [0-9.]+ ms/tick, open [0-9.]+ ms/tick")
    message(FATAL_ERROR "Missing measurement for ${case}:\n${stdout}")
  endif()
endforeach()
if(NOT stdout MATCHES "8 maps, 9 entries, slowest load" OR NOT stdout MATCHES "SA budget PASS")
  message(FATAL_ERROR "Missing campaign budget verdict:\n${stdout}")
endif()

execute_process(
  COMMAND ${EMULATOR} "${BENCH}" "${BASE}" --mission-pack
  RESULT_VARIABLE status OUTPUT_VARIABLE stdout ERROR_VARIABLE stderr)
if(NOT status EQUAL 2 OR NOT stderr MATCHES "usage: sa_bench")
  message(FATAL_ERROR "Missing pack path must produce usage: ${stdout}\n${stderr}")
endif()
