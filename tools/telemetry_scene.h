/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_TELEMETRY_SCENE_H
#define SWAT3_TELEMETRY_SCENE_H

#define DECK(x0,x1,y,z0,z1,room,tint) \
  {MAP_MATERIAL("floor"), {0,1,0}, {{x0,y,z0},{x1,y,z0},{x1,y,z1},{x0,y,z1}}, tint, room, 108}
#define SLAB_TOP(y,room) \
  {MAP_MATERIAL("ceiling"), {0,-1,0}, {{-160,y,-120},{-160,y,120},{128,y,120},{128,y,-120}}, \
   0xb1bcbfff, room, 100}
#define TELEMETRY_ZWALL(z,x0,x1,y0,y1,nz,room,tint) \
  {MAP_MATERIAL("concrete"), {0,0,nz}, {{x0,y0,z},{x1,y0,z},{x1,y1,z},{x0,y1,z}}, tint, room, 126}
#define DECK_ROOM(y,y_top,room,tint) \
  DECK(-160,128,y,-120,120,room,tint), SLAB_TOP(y_top,room), \
  XWALL(-160,y,y_top,-120,120,1,room,tint), \
  TELEMETRY_ZWALL(-120,-160,128,y,y_top,1,room,tint), \
  TELEMETRY_ZWALL(120,-160,128,y,y_top,-1,room,tint)
#define DECK_ENTRY(y,top,z0,z1,room,tint) \
  XWALL(128,y,top,-120,z0,-1,room,tint), \
  XWALL(128,y,top,z1,120,-1,room,tint), \
  XWALL(128,y+94,top,z0,z1,-1,room,tint)
#define STAIR_UP(x,y) \
  DECK(x,x+24,y,-104,-24,1,0xb7c9c8ff), \
  XWALL(x,y-12,y,-104,-24,-1,1,0x839491ff)
#define STAIR_RETURN(x,y) \
  DECK(x,x+24,y,24,104,1,0xb7c9c8ff), \
  XWALL(x+24,y-12,y,24,104,1,1,0x839491ff)

static const struct face telemetry_world[] = {
  DECK_ROOM(0,144,0,0x9eb5bfff),
  DECK_ENTRY(0,144,-104,-24,0,0xa5c1c5ff),
  DECK_ROOM(144,264,2,0xb5cbb9ff),
  DECK_ENTRY(144,264,24,104,2,0xb8c7b4ff),
  STAIR_UP(128,12), STAIR_UP(152,24), STAIR_UP(176,36),
  STAIR_UP(200,48), STAIR_UP(224,60), STAIR_UP(248,72),
  DECK(272,376,72,-104,104,1,0xafc4bfff),
  STAIR_RETURN(248,84), STAIR_RETURN(224,96), STAIR_RETURN(200,108),
  STAIR_RETURN(176,120), STAIR_RETURN(152,132), STAIR_RETURN(128,144),
  TELEMETRY_ZWALL(-104,128,376,0,264,1,1,0xa7bab8ff),
  TELEMETRY_ZWALL(104,128,376,0,264,-1,1,0xa7bab8ff),
  TELEMETRY_ZWALL(-24,128,272,0,264,-1,1,0x91a8a5ff),
  TELEMETRY_ZWALL(24,128,272,0,264,1,1,0x91a8a5ff),
  XWALL(376,72,264,-104,104,-1,1,0x9eafaeff)
};

#undef STAIR_RETURN
#undef STAIR_UP
#undef DECK_ENTRY
#undef DECK_ROOM
#undef TELEMETRY_ZWALL
#undef SLAB_TOP
#undef DECK

static const struct face telemetry_doors[] = {
  {MAP_MATERIAL("door"), {-1,0,0}, {{128,0,-104},{128,94,-104},{128,94,-24},{128,0,-24}},
   0xcfb59bff, UINT32_MAX, 0},
  {MAP_MATERIAL("door"), {-1,0,0}, {{128,144,24},{128,238,24},{128,238,104},{128,144,104}},
   0xc1c192ff, UINT32_MAX, 0}
};

static const struct map_fixture telemetry_fixtures[] = {
  {-126,0,-86,-68,78,-30, MAP_MATERIAL("rack"), 0xaaaca2ff, 0},
  {-126,0,7,-68,80,63, MAP_MATERIAL("rack"), 0x9baeb0ff, 0},
  {-132,144,-91,-56,195,-32, MAP_MATERIAL("console"), 0xc2cbbbff, 2},
  {-132,144,20,-68,224,82, MAP_MATERIAL("rack"), 0x9db2b4ff, 2}
};

static const struct entity telemetry_entities[] = {
  {0, {{"classname", "worldspawn"},
       {"EntryRadio", "Dispatch: Find the technician on the upper deck at Telemetry House."}}},
  {-1, {{"classname", "cell"}, {"targetname", "equipment"}, {"cell_index", "0"},
        {"origin", "0 40 -64"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "field_dry"}}},
  {-1, {{"classname", "cell"}, {"targetname", "service_stairs"}, {"cell_index", "1"},
        {"origin", "240 72 0"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "field_hall"}}},
  {-1, {{"classname", "cell"}, {"targetname", "instruments"}, {"cell_index", "2"},
        {"origin", "0 184 64"}, {"NoiseLevel", "1"}, {"SoundEnvironment", "field_office"}}},
  {1, {{"classname", "Door"}, {"origin", "128 0 -104"}, {"origin2", "128 0 -24"},
       {"MaxAngle", "90"}}},
  {2, {{"classname", "Door"}, {"origin", "128 144 24"}, {"origin2", "128 144 104"},
       {"MaxAngle", "90"}}},
  /* Ordered centers of the stair treads, landing and adjoining rooms. */
  {-1, {{"classname", "squad_waypoint"}, {"origin", "-8 0 -64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "101 0 -64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "159 24 -64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "225 60 -64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "301 72 -64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "301 72 64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "227 108 64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "159 132 64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "100 144 64"}}},
  {-1, {{"classname", "squad_waypoint"}, {"origin", "-30 144 64"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "0 0 -64"}, {"angle", "0"},
        {"EntryPort", "0"}, {"Position", "0"}}},
  COOP_START("-41 0 -62", "0"),
  COOP_START("25 0 -62", "0"),
  COOP_START("78 0 -62", "0"),
  COOP_START("-41 0 -10", "0"),
  COOP_START("25 0 -10", "0"),
  COOP_START("78 0 -10", "0"),
  COOP_START("-41 0 54", "0"),
  COOP_START("25 0 54", "0"),
  COOP_START("78 0 54", "0"),
  {-1, {{"classname", "char_start"}, {"origin", "38 160 64"}, {"angle", "180"},
        {"targetname", "Telemetry technician"}, {"Type", "2"}, {"Friendly", "1"}}}
};
#endif
