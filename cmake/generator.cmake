# SPDX-License-Identifier: GPL-3.0-or-later
file(WRITE "${STAGE}/data/missioninfo.dat" [=[
generator
{
Mission_Info
{
MapName generator
ShortName "Generator Hall"
Estab_Bmp generator_plan.bmp
[FullDesc]
The Signal Vault operator reported a mechanic still at the old generator depot. Enter through the intake room, bring the mechanic out, and switch off the generator before leaving.
The generator masks quiet sounds in the hall. Use the Toolkit on the cutoff panel by the south wall.
On a controller, open Commands with Back. Press Right until Toolkit is selected, then press A to use it.
[End]
}
Entrypoints
{
0 Intake Room
}
}
]=])
file(WRITE "${STAGE}/data/missionsounds.dat" [=[
SoundEnvironments
{
  intake_dry 0 0 0 0
  turbine_hall 2 3 2 0.05
}

Sounds
{
  GeneratorHum GeneratorLoop 70 20 400 1
}
]=])
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E tar cf "${OUT}/Missions/generator.zip" --format=zip mission data sound briefing
  WORKING_DIRECTORY "${STAGE}"
  COMMAND_ERROR_IS_FATAL ANY)
