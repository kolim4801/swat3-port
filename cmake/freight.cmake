# SPDX-License-Identifier: GPL-3.0-or-later
file(WRITE "${STAGE}/data/missioninfo.dat" [=[
freight
{
Mission_Info
{
MapName freight
ShortName "Freight Records"
Estab_Bmp freight_plan.bmp
[FullDesc]
The technician traced the interrupted shipments to Freight Records. One armed intruder has taken the archivist hostage. Bring the archivist out safely and resolve the threat.
Recover the weapon as evidence. Dispatch needs it before closing the assignment.
[End]
}
Entrypoints
{
0 Freight intake
}
}
]=])
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT}/Missions/freight.zip" --format=zip mission data sound briefing
  WORKING_DIRECTORY "${STAGE}"
  COMMAND_ERROR_IS_FATAL ANY)
