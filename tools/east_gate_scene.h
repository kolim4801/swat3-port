/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_EAST_GATE_SCENE_H
#define SWAT3_EAST_GATE_SCENE_H

#define GATE_SURFACES(x0,x1,z0,z1,room,tint) \
  {MAP_MATERIAL("floor"), {0,1,0}, {{x0,0,z0},{x1,0,z0},{x1,0,z1},{x0,0,z1}}, tint, room, 80}, \
  {MAP_MATERIAL("ceiling"), {0,-1,0}, {{x0,120,z0},{x0,120,z1},{x1,120,z1},{x1,120,z0}}, tint, room, 96}

static const struct face gate_world[] = {
  GATE_SURFACES(-256,-64,-124,52,0,0x829aa9ff),
  ZWALL(-124,-256,-64,1,0,0x9aafbdff), ZWALL(52,-256,-64,-1,0,0x87a3b6ff),
  XWALL(-256,0,120,-124,52,1,0,0x94a8b6ff),
  XWALL(-64,0,120,-124,-84,-1,0,0x8c9fadff),
  XWALL(-64,0,120,-12,52,-1,0,0x8c9fadff),
  XWALL(-64,94,120,-84,-12,-1,0,0x8c9fadff),

  GATE_SURFACES(-64,144,-124,52,1,0xb6af95ff),
  ZWALL(-124,-64,144,1,1,0xb5a787ff), XWALL(144,0,120,-124,52,-1,1,0xb1a08bff),
  ZWALL(52,-64,48,-1,1,0xa7a393ff), ZWALL(52,120,144,-1,1,0xa7a393ff),
  {MAP_MATERIAL("panel"), {0,0,-1}, {{48,94,52},{120,94,52},{120,120,52},{48,120,52}},
   0xb1ac95ff, 1, 120},

  GATE_SURFACES(-64,144,52,250,2,0xa2b4a5ff),
  XWALL(-64,0,120,52,250,1,2,0x9db2a3ff), XWALL(144,0,120,52,250,-1,2,0x9fb4a9ff),
  ZWALL(250,-64,144,-1,2,0x83a29dff)
};
#undef GATE_SURFACES

static const struct face gate_doors[] = {
  {MAP_MATERIAL("door"), {-1,0,0}, {{-64,0,-84},{-64,94,-84},{-64,94,-12},{-64,0,-12}},
   0x91b0bcff, UINT32_MAX, 0},
  {MAP_MATERIAL("door"), {0,0,-1}, {{48,0,52},{120,0,52},{120,94,52},{48,94,52}},
   0xa3bda1ff, UINT32_MAX, 0}
};

static const struct map_fixture gate_fixtures[] = {
  {-230,0,-117,-184,48,-80, MAP_MATERIAL("steel"), 0x93a5bcff, 0},
  {-42,0,-116,38,47,-87, MAP_MATERIAL("console"), 0xb2a787ff, 1},
  {120,0,-6,140,79,47, MAP_MATERIAL("rack"), 0xaeb099ff, 1},
  {-39,0,127,30,48,203, MAP_MATERIAL("steel"), 0xa0ad9cff, 2},
  {46,0,214,113,42,238, MAP_MATERIAL("console"), 0xa3bd98ff, 2}
};

static const struct entity gate_entities[] = {
  {0, {{"classname", "worldspawn"}, {"MissionExitCell", "Exit Platform"},
       {"EntryRadio", "Dispatch: Secure the controller and reach the exit platform."}}},
  {-1, {{"classname", "cell"}, {"targetname", "Entry Hall"}, {"cell_index", "0"},
        {"origin", "-165 40 -48"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "field_dry"}}},
  {-1, {{"classname", "cell"}, {"targetname", "Dispatch"}, {"cell_index", "1"},
        {"origin", "40 40 -36"}, {"NoiseLevel", "4"}, {"SoundEnvironment", "field_office"}}},
  {-1, {{"classname", "cell"}, {"targetname", "Exit Platform"}, {"cell_index", "2"},
        {"origin", "84 40 151"}, {"NoiseLevel", "1"}, {"SoundEnvironment", "field_hall"}}},
  {1, {{"classname", "Door"}, {"origin", "-64 0 -84"}, {"origin2", "-64 0 -12"}, {"MaxAngle", "90"}}},
  {2, {{"classname", "Door"}, {"origin", "120 0 52"}, {"origin2", "48 0 52"}, {"MaxAngle", "90"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "-163 0 -48"}, {"angle", "0"},
        {"EntryPort", "0"}, {"Position", "0"}}},
  COOP_START("-230 0 -56", "0"),
  COOP_START("-124 0 -93", "0"),
  COOP_START("-104 0 -56", "0"),
  COOP_START("-230 0 -16", "0"),
  COOP_START("-181 0 -16", "0"),
  COOP_START("-104 0 -16", "0"),
  COOP_START("-230 0 23", "0"),
  COOP_START("-181 0 23", "0"),
  COOP_START("-104 0 23", "0"),
  {-1, {{"classname", "char_start"}, {"origin", "66 0 -48"}, {"angle", "90"},
        {"targetname", "Terminal controller"}, {"Type", "2"}, {"Friendly", "1"}}}
};
#endif
