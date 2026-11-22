/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_SIGNAL_SCENE_H
#define SWAT3_SIGNAL_SCENE_H

#define SIGNAL_ROOM(x0,x1,room,tint,roof) \
  FLOOR(x0,x1,room,tint), ROOF(x0,x1,room,roof), \
  ZWALL(-144,x0,x1,1,room,tint), ZWALL(144,x0,x1,-1,room,tint)
#define SIGNAL_DIVIDER(x,room) \
  XWALL(x,0,120,-144,-44,-1,room,0x8c98a5ff), \
  XWALL(x,0,120,44,144,-1,room,0x8c98a5ff), \
  XWALL(x,94,120,-44,44,-1,room,0x8c98a5ff)

static const struct face signal_world[] = {
  SIGNAL_ROOM(-340,-112,0,0xa8bbc7ff,0xc0ccd3ff),
  XWALL(-340,0,120,-144,144,1,0,0xabbcc6ff),
  SIGNAL_DIVIDER(-112,0),
  SIGNAL_ROOM(-112,112,1,0x475764ff,0x3e4b53ff),
  SIGNAL_DIVIDER(112,1),
  SIGNAL_ROOM(112,340,2,0x9aab9dff,0xa7bcaeff),
  XWALL(340,0,120,-144,144,-1,2,0xaabfafff)
};

#undef SIGNAL_ROOM
#undef SIGNAL_DIVIDER

static const struct face signal_doors[] = {
  {MAP_MATERIAL("door"), {-1,0,0}, {{-112,0,-44},{-112,94,-44},{-112,94,44},{-112,0,44}},
   0x718092ff, UINT32_MAX, 0},
  {MAP_MATERIAL("door"), {-1,0,0}, {{112,0,-44},{112,94,-44},{112,94,44},{112,0,44}},
   0x77867dff, UINT32_MAX, 0}
};

static const struct map_fixture signal_fixtures[] = {
  {-290,0,-121,-243,74,-69, MAP_MATERIAL("rack"), 0x9dadbaff, 0},
  {-233,0,-123,-194,72,-68, MAP_MATERIAL("rack"), 0x91a6b6ff, 0},
  {-64,0,65,-17,87,119, MAP_MATERIAL("rack"), 0x536572ff, 1},
  {6,0,80,62,72,119, MAP_MATERIAL("console"), 0x596b70ff, 1},
  {-54,0,-133,32,41,-80, MAP_MATERIAL("steel"), 0x526574ff, 1},
  {184,0,65,270,37,116, MAP_MATERIAL("console"), 0x9eae9cff, 2},
  {257,0,-122,297,72,-75, MAP_MATERIAL("rack"), 0x9aafa1ff, 2}
};

static const struct entity signal_entities[] = {
  {0, {{"classname", "worldspawn"},
       {"EntryRadio", "Dispatch: Find the operator in the unlit Signal Vault."}}},
  {-1, {{"classname", "cell"}, {"targetname", "loading_annex"}, {"cell_index", "0"},
        {"origin", "-226 40 0"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "field_service"}}},
  {-1, {{"classname", "cell"}, {"targetname", "signal_vault"}, {"cell_index", "1"},
        {"origin", "0 40 0"}, {"NoiseLevel", "5"}, {"UseFlashlight", "1"}, {"SoundEnvironment", "field_hall"}}},
  {-1, {{"classname", "cell"}, {"targetname", "service_bypass"}, {"cell_index", "2"},
        {"origin", "226 40 0"}, {"NoiseLevel", "2"}, {"SoundEnvironment", "field_dry"}}},
  {1, {{"classname", "Door"}, {"origin", "-112 0 -44"}, {"origin2", "-112 0 44"},
       {"MaxAngle", "90"}}},
  {2, {{"classname", "Door"}, {"origin", "112 0 -44"}, {"origin2", "112 0 44"},
       {"MaxAngle", "90"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "-192 0 0"}, {"angle", "0"},
        {"EntryPort", "0"}, {"Position", "0"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "192 0 0"}, {"angle", "180"},
        {"EntryPort", "1"}, {"Position", "0"}}},
  COOP_START("-300 0 -42", "0"),
  COOP_START("-258 0 -42", "0"),
  COOP_START("-152 0 -42", "0"),
  COOP_START("-300 0 32", "0"),
  COOP_START("-258 0 32", "0"),
  COOP_START("-152 0 32", "0"),
  COOP_START("-300 0 93", "0"),
  COOP_START("-258 0 93", "0"),
  COOP_START("-152 0 93", "0"),

  COOP_START("150 0 -45", "1"),
  COOP_START("234 0 -45", "1"),
  COOP_START("296 0 -45", "1"),
  COOP_START("150 0 0", "1"),
  COOP_START("234 0 0", "1"),
  COOP_START("296 0 0", "1"),
  COOP_START("150 0 45", "1"),
  COOP_START("234 0 45", "1"),
  COOP_START("296 0 45", "1"),
  {-1, {{"classname", "char_start"}, {"origin", "0 0 12"}, {"angle", "90"},
        {"targetname", "Vault operator"}, {"Type", "2"}, {"Friendly", "1"}}}
};
#endif
