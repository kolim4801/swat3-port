# SPDX-License-Identifier: GPL-3.0-or-later
file(WRITE "${STAGE}/data/missioninfo.dat" [=[
signalvault
{
Mission_Info
{
MapName signalvault
ShortName "Signal Vault"
Estab_Bmp signalvault_plan.bmp
[FullDesc]
The records recovered at the freight archive led to Signal Vault. The operator stayed behind when the central room lost power. Locate the operator and bring them out.
Choose Loading Annex on the west side or Service Bypass on the east side. Both doors lead into the dark vault.
[End]
}
Entrypoints
{
0 Loading Annex
1 Service Bypass
}
}
]=])
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT}/Missions/signalvault.zip" --format=zip mission data sound briefing
  WORKING_DIRECTORY "${STAGE}"
  COMMAND_ERROR_IS_FATAL ANY)
