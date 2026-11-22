# SPDX-License-Identifier: GPL-3.0-or-later
file(WRITE "${STAGE}/data/missioninfo.dat" [=[
telemetry
{
Mission_Info
{
MapName telemetry
ShortName "Telemetry House"
Estab_Bmp telemetry_plan.bmp
[FullDesc]
The Cooling Exchange supervisor confirmed that one technician stayed at Telemetry House to restore the equipment. Locate the technician on the upper deck and bring them to safety.
The lower and upper doors connect through the service stairs. The green marker shows the lower entry.
[End]
}
Entrypoints
{
0 Equipment deck
}
}
]=])
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT}/Missions/telemetry.zip" --format=zip mission data sound briefing
  WORKING_DIRECTORY "${STAGE}"
  COMMAND_ERROR_IS_FATAL ANY)
