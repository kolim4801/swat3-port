/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_SWITCHYARD_SCENE_H
#define SWAT3_SWITCHYARD_SCENE_H

#define SERVICE_ROOM(x0, x1, cell, tint) \
  FLOOR(x0, x1, cell, tint), ROOF(x0, x1, cell, 0xd1d4d0ff), \
  ZWALL(-144, x0, x1, 1, cell, tint), ZWALL(144, x0, x1, -1, cell, tint)
#define SERVICE_DIVIDER(x, cell) \
  XWALL(x, 0, 120, -144, -40, -1, cell, 0xbfcfcdff), \
  XWALL(x, 0, 120, 40, 144, -1, cell, 0xbfcfcdff), \
  XWALL(x, 94, 120, -40, 40, -1, cell, 0xbfcfcdff)

static const struct face switch_world[] = {
  SERVICE_ROOM(-384, -112, 0, 0xc4c9d7ff),
  XWALL(-384, 0, 120, -144, 144, 1, 0, 0xb9cbd6ff),
  SERVICE_DIVIDER(-112, 0),
  SERVICE_ROOM(-112, 112, 1, 0xd3c9bbff),
  SERVICE_DIVIDER(112, 1),
  SERVICE_ROOM(112, 384, 2, 0xbccfbfff),
  XWALL(384, 0, 120, -144, 144, -1, 2, 0xced3c5ff)
};
#undef SERVICE_ROOM
#undef SERVICE_DIVIDER

static const struct face switch_doors[] = {
  {MAP_MATERIAL("door"), {-1,0,0}, {{-112,0,-40},{-112,94,-40},{-112,94,40},{-112,0,40}},
   0xd3d7baff, UINT32_MAX, 0},
  {MAP_MATERIAL("door"), {-1,0,0}, {{112,0,-40},{112,94,-40},{112,94,40},{112,0,40}},
   0xd6c1baff, UINT32_MAX, 0}
};

static const struct map_fixture switch_fixtures[] = {
  {-352, 0, 70, -294, 61, 128, MAP_MATERIAL("rack"), 0xbac9d5ff, 0},
  {-38, 0, -126, 40, 38, -73, MAP_MATERIAL("console"), 0xd5cbbcff, 1},
  {211, 0, 70, 260, 72, 130, MAP_MATERIAL("rack"), 0xc4d7bdff, 2},
  {263, 0, 70, 312, 73, 130, MAP_MATERIAL("rack"), 0xc4d7bdff, 2},
};

static const struct entity switch_entities[] = {
  {0, {{"classname", "worldspawn"},
       {"EntryRadio", "Dispatch: Locate both workers at Switchyard Service."}}},
  {-1, {{"classname", "cell"}, {"targetname", "receiving"}, {"cell_index", "0"},
        {"origin", "-246 40 0"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "field_dry"}}},
  {-1, {{"classname", "cell"}, {"targetname", "console"}, {"cell_index", "1"},
        {"origin", "0 40 0"}, {"NoiseLevel", "3"}, {"SoundEnvironment", "field_service"}}},
  {-1, {{"classname", "cell"}, {"targetname", "service"}, {"cell_index", "2"},
        {"origin", "246 40 0"}, {"NoiseLevel", "4"}, {"UseFlashlight", "1"}, {"SoundEnvironment", "field_hall"}}},
  {1, {{"classname", "Door"}, {"origin", "-112 0 -40"}, {"origin2", "-112 0 40"},
       {"MaxAngle", "90"}}},
  {2, {{"classname", "Door"}, {"origin", "112 0 -40"}, {"origin2", "112 0 40"},
       {"MaxAngle", "90"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "-216 0 0"}, {"angle", "0"},
        {"EntryPort", "0"}, {"Position", "0"}}},
  COOP_START("-320 0 -70", "0"),
  COOP_START("-270 0 -70", "0"),
  COOP_START("-184 0 -70", "0"),
  COOP_START("-320 0 -25", "0"),
  COOP_START("-270 0 -25", "0"),
  COOP_START("-184 0 -25", "0"),
  COOP_START("-320 0 30", "0"),
  COOP_START("-270 0 30", "0"),
  COOP_START("-184 0 30", "0"),
  {-1, {{"classname", "char_start"}, {"origin", "-3 0 21"}, {"angle", "180"},
        {"targetname", "Console worker"}, {"Type", "2"}, {"Friendly", "1"}}},
  {-1, {{"classname", "char_start"}, {"origin", "243 0 -18"}, {"angle", "180"},
        {"targetname", "Service technician"}, {"Type", "2"}, {"Friendly", "1"}}}
};

#endif
