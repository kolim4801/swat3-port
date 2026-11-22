/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_FREIGHT_SCENE_H
#define SWAT3_FREIGHT_SCENE_H

#define FREIGHT_ROOM(x0,x1,cell,tint) \
  FLOOR(x0,x1,cell,tint), ROOF(x0,x1,cell,0xb3bcc5ff), \
  ZWALL(-144,x0,x1,1,cell,tint), ZWALL(144,x0,x1,-1,cell,tint)
#define FREIGHT_DIVIDER(x,z0,z1,cell,tint) \
  XWALL(x,0,120,-144,z0,-1,cell,tint), \
  XWALL(x,0,120,z1,144,-1,cell,tint), \
  XWALL(x,94,120,z0,z1,-1,cell,tint)

static const struct face freight_world[] = {
  FREIGHT_ROOM(-276,-72,0,0xb8c7d9ff),
  XWALL(-276,0,120,-144,144,1,0,0x90a7bdff),
  FREIGHT_DIVIDER(-72,-112,-32,0,0xacb8b9ff),
  FREIGHT_ROOM(-72,120,1,0xc4b49dff),
  FREIGHT_DIVIDER(120,32,112,1,0xb2b9bdff),
  FREIGHT_ROOM(120,312,2,0x9eafaaff),
  XWALL(312,0,120,-144,144,-1,2,0xaabfb6ff)
};

#undef FREIGHT_ROOM
#undef FREIGHT_DIVIDER

static const struct face freight_doors[] = {
  {MAP_MATERIAL("door"), {-1,0,0}, {{-72,0,-112},{-72,94,-112},{-72,94,-32},{-72,0,-32}},
   0xb5a47eff, UINT32_MAX, 0},
  {MAP_MATERIAL("door"), {-1,0,0}, {{120,0,32},{120,94,32},{120,94,112},{120,0,112}},
   0x98b2a8ff, UINT32_MAX, 0}
};

static const struct map_fixture freight_fixtures[] = {
  {-243,0,61,-196,66,125, MAP_MATERIAL("rack"), 0x97a9baff, 0},
  {-188,0,61,-141,66,125, MAP_MATERIAL("rack"), 0x97a9baff, 0},
  {30,0,-136,94,30,-113, MAP_MATERIAL("steel"), 0xae9a88ff, 1},
  {-53,0,62,-8,51,123, MAP_MATERIAL("console"), 0xc4b7a0ff, 1},
  {191,0,-122,256,74,-68, MAP_MATERIAL("rack"), 0xa1afa9ff, 2},
  {247,0,86,290,43,129, MAP_MATERIAL("console"), 0xb6bab2ff, 2}
};

static const struct entity freight_entities[] = {
  {0, {{"classname", "worldspawn"}, {"EvidenceRequired", "1"},
       {"EntryRadio", "Dispatch: Secure the archivist and collect the weapon at Freight Records."}}},
  {-1, {{"classname", "cell"}, {"targetname", "intake"}, {"cell_index", "0"},
        {"origin", "-168 40 -72"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "field_service"}}},
  {-1, {{"classname", "cell"}, {"targetname", "sorting"}, {"cell_index", "1"},
        {"origin", "24 40 0"}, {"NoiseLevel", "4"}, {"SoundEnvironment", "field_hall"}}},
  {-1, {{"classname", "cell"}, {"targetname", "records"}, {"cell_index", "2"},
        {"origin", "216 40 72"}, {"NoiseLevel", "2"}, {"SoundEnvironment", "field_dry"}}},
  {1, {{"classname", "Door"}, {"origin", "-72 0 -112"}, {"origin2", "-72 0 -32"},
       {"MaxAngle", "90"}}},
  {2, {{"classname", "Door"}, {"origin", "120 0 32"}, {"origin2", "120 0 112"},
       {"MaxAngle", "90"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "-153 0 -72"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "-101 0 -72"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "-42 0 -72"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "42 0 -72"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "42 0 72"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "90 0 72"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "149 0 72"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "224 0 72"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "-179 0 -72"}, {"angle", "0"},
        {"EntryPort", "0"}, {"Position", "0"}}},
  COOP_START("-245 0 -95", "0"),
  COOP_START("-196 0 -95", "0"),
  COOP_START("-112 0 -95", "0"),
  COOP_START("-245 0 -32", "0"),
  COOP_START("-196 0 -32", "0"),
  COOP_START("-112 0 -32", "0"),
  COOP_START("-245 0 23", "0"),
  COOP_START("-196 0 23", "0"),
  COOP_START("-112 0 23", "0"),
  {-1, {{"classname", "char_start"}, {"origin", "44 0 -72"}, {"angle", "0"},
        {"targetname", "Intruder"}, {"Type", "3"}, {"Weapon", "3"}}},
  {-1, {{"classname", "char_start"}, {"origin", "216 0 72"}, {"angle", "180"},
        {"targetname", "Archivist"}, {"Type", "4"}, {"Friendly", "1"}}}
};
#endif
