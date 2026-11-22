# SPDX-License-Identifier: GPL-3.0-or-later
file(WRITE "${STAGE}/data/missioninfo.dat" [=[
cooling
{
Mission_Info
{
MapName cooling
ShortName "Cooling Exchange"
Estab_Bmp cooling_plan.bmp
[FullDesc]
The recovered service workers are accounted for. Their supervisor is still inside Cooling Exchange. Locate the supervisor and report their status.
The inspection wing connects to monitoring directly and through two service rooms. Door positions change what you can hear along either route.
[End]
}
Entrypoints
{
0 Inspection wing
}
}
]=])
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT}/Missions/cooling.zip" --format=zip mission data sound briefing
  WORKING_DIRECTORY "${STAGE}"
  COMMAND_ERROR_IS_FATAL ANY)
