/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_GENERATOR_SCENE_H
#define SWAT3_GENERATOR_SCENE_H

static const struct face generator_world[] = {
  FLOOR(-246,0,0,0x9cacb5ff), ROOF(-246,0,0,0xb7c7ceff),
  XWALL(-246,0,120,-144,144,1,0,0x91a3adff),
  ZWALL(-144,-246,0,1,0,0x9bafb9ff), ZWALL(144,-246,0,-1,0,0x9bafb9ff),
  XWALL(0,0,120,-144,-44,-1,0,0x9ba5aeff),
  XWALL(0,0,120,44,144,-1,0,0x9ba5aeff),
  XWALL(0,94,120,-44,44,-1,0,0x9ba5aeff),
  FLOOR(0,264,1,0xc2a780ff), ROOF(0,264,1,0xc7bca8ff),
  XWALL(264,0,120,-144,144,-1,1,0xc4ad8aff),
  ZWALL(-144,0,264,1,1,0xc4ad8aff), ZWALL(144,0,264,-1,1,0xc4ad8aff)
};

static const struct face generator_doors[] = {
  {MAP_MATERIAL("door"), {-1,0,0}, {{0,0,-44},{0,94,-44},{0,94,44},{0,0,44}},
   0xaeb8bfff, UINT32_MAX, 0}
};

static const struct map_fixture generator_fixtures[] = {
  {-210,0,-127,-146,41,-75, MAP_MATERIAL("steel"), 0x91a4b0ff, 0},
  {112,0,-122,221,57,-64, MAP_MATERIAL("rack"), 0xa2987fff, 1},
  {120,57,-116,212,64,-65, MAP_MATERIAL("steel"), 0xbba78bff, 1},
  {135,0,56,176,58,113, MAP_MATERIAL("console"), 0xbaa575ff, 1},
  {209,0,68,239,85,118, MAP_MATERIAL("rack"), 0xa2947eff, 1}
};

static const struct face generator_switch = {
  MAP_MATERIAL("console"), {0,0,-1}, {{155,32,54},{155,50,54},{171,50,54},{171,32,54}},
  0xc5b382ff, UINT32_MAX, 0
};

static const struct entity generator_entities[] = {
  {0, {{"classname", "worldspawn"},
       {"EntryRadio", "Dispatch: Shut down the generator and bring the mechanic out."}}},
  {-1, {{"classname", "cell"}, {"targetname", "intake"}, {"cell_index", "0"},
        {"origin", "-123 40 0"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "intake_dry"}}},
  {-1, {{"classname", "cell"}, {"targetname", "generator_hall"}, {"cell_index", "1"},
        {"origin", "132 40 0"}, {"NoiseLevel", "9"}, {"SoundEnvironment", "turbine_hall"}}},
  {1, {{"classname", "Door"}, {"origin", "0 0 -44"}, {"origin2", "0 0 44"},
       {"MaxAngle", "90"}}},
  {2, {{"classname", "Trigger_Device"}, {"targetname", "Generator cutoff"},
       {"spawnflags", "32"}, {"NoiseCell", "generator_hall"}, {"QuietNoiseLevel", "0"},
       {"RequiredForMission", "1"}}},
  {-1, {{"classname", "soundent"}, {"origin", "165 42 -63"}, {"SoundName", "GeneratorHum"},
        {"spawnflags", "1"}, {"SilencedWithCell", "generator_hall"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "-96 0 0"}, {"angle", "0"},
        {"EntryPort", "0"}, {"Position", "0"}}},
  COOP_START("-214 0 -45", "0"),
  COOP_START("-158 0 -45", "0"),
  COOP_START("-42 0 -45", "0"),
  COOP_START("-214 0 12", "0"),
  COOP_START("-158 0 12", "0"),
  COOP_START("-42 0 12", "0"),
  COOP_START("-214 0 76", "0"),
  COOP_START("-158 0 76", "0"),
  COOP_START("-42 0 76", "0"),
  {-1, {{"classname", "char_start"}, {"origin", "128 0 0"}, {"angle", "90"},
        {"targetname", "Generator mechanic"}, {"Type", "2"}, {"Friendly", "1"}}}
};
#endif
