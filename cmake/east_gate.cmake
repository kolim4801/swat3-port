# SPDX-License-Identifier: GPL-3.0-or-later
file(WRITE "${STAGE}/data/missioninfo.dat" [=[
eastgate
{
Mission_Info
{
MapName eastgate
ShortName "East Gate Terminal"
Estab_Bmp eastgate_plan.bmp
[FullDesc]
The mechanic's report has reopened East Gate Terminal. The controller stayed in Dispatch to coordinate the shutdown. Secure the controller, then go through the service door to the Exit Platform marked in blue.
The platform is around a corner from the entry hall. Listen at both doors before moving through.
[End]
}
Entrypoints
{
0 Entry Hall
}
}
]=])
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT}/Missions/eastgate.zip" --format=zip mission data sound briefing
  WORKING_DIRECTORY "${STAGE}"
  COMMAND_ERROR_IS_FATAL ANY)
