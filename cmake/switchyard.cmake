# SPDX-License-Identifier: GPL-3.0-or-later
file(WRITE "${STAGE}/data/missioninfo.dat" [=[
switchyard
{
Mission_Info
{
MapName switchyard
ShortName "Switchyard Service"
Estab_Bmp switchyard_plan.bmp
[FullDesc]
The worker located at Relay Annex identified two missing colleagues. Locate the console worker and the technician in the service bay, then report their status.
Start in receiving. The console room connects the entry to the service bay. Its doors affect what you can see and hear.
[End]
}
Entrypoints
{
0 Receiving
}
}
]=])
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT}/Missions/switchyard.zip" --format=zip mission data sound briefing
  WORKING_DIRECTORY "${STAGE}"
  COMMAND_ERROR_IS_FATAL ANY)
