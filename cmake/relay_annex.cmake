file(WRITE "${STAGE}/data/missioninfo.dat" [=[
relayannex
{
Mission_Info
{
MapName relayannex
ShortName "Relay Annex"
Estab_Bmp relayannex_plan.bmp
[FullDesc]
Dispatch has lost contact with a technician at the Relay Annex. Find the technician in the east room and report their status.
The west dispatch room is your entry point. Check your team and equipment before deployment.
[End]
}
Entrypoints
{
0 West dispatch
}
}
]=])
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT}/Missions/relayannex.zip" --format=zip mission data sound briefing
  WORKING_DIRECTORY "${STAGE}"
  COMMAND_ERROR_IS_FATAL ANY)
