/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_COOLING_SCENE_H
#define SWAT3_COOLING_SCENE_H

#define SLAB(m,x0,x1,z0,z1,y,ny,cell,tint,span) \
  {MAP_MATERIAL(m), {0,ny,0}, {{x0,y,z0},{x1,y,z0},{x1,y,z1},{x0,y,z1}}, tint, cell, span}
#define ZFACE(z,x0,x1,y0,y1,nz,cell,tint) \
  {MAP_MATERIAL("panel"), {0,0,nz}, {{x0,y0,z},{x0,y1,z},{x1,y1,z},{x1,y0,z}}, tint, cell, 120}
#define DECK(x0,x1,z0,z1,cell,color) \
  SLAB("floor",x0,x1,z0,z1,0,1,cell,color,80), \
  SLAB("ceiling",x0,x1,z0,z1,120,-1,cell,0xc9d5d2ff,96)

static const struct face cooling_world[] = {
  DECK(-176,0,-144,0,0,0xc5d2dcff),
  DECK(0,176,-144,0,1,0xc6d4cdff),
  DECK(-176,0,0,144,2,0xd6cebeff),
  DECK(0,176,0,144,3,0xbfd1d1ff),
  XWALL(-176,0,120,-144,0,1,0,0xc5d2dcff),
  XWALL(-176,0,120,0,144,1,2,0xd6cebeff),
  XWALL(176,0,120,-144,0,-1,1,0xc6d4cdff),
  XWALL(176,0,120,0,144,-1,3,0xbfd1d1ff),
  ZFACE(-144,-176,0,0,120,1,0,0xc5d2dcff),
  ZFACE(-144,0,176,0,120,1,1,0xc6d4cdff),
  ZFACE(144,-176,0,0,120,-1,2,0xd6cebeff),
  ZFACE(144,0,176,0,120,-1,3,0xbfd1d1ff),
  XWALL(0,0,120,-144,-108,-1,0,0xc0cfcbff),
  XWALL(0,0,120,-36,0,-1,0,0xc0cfcbff),
  XWALL(0,94,120,-108,-36,-1,0,0xc0cfcbff),
  XWALL(0,0,120,0,36,-1,2,0xc0cfcbff),
  XWALL(0,0,120,108,144,-1,2,0xc0cfcbff),
  XWALL(0,94,120,36,108,-1,2,0xc0cfcbff),
  ZFACE(0,-176,-124,0,120,-1,0,0xc0cfcbff),
  ZFACE(0,-52,0,0,120,-1,0,0xc0cfcbff),
  ZFACE(0,-124,-52,94,120,-1,0,0xc0cfcbff),
  ZFACE(0,0,52,0,120,-1,1,0xc0cfcbff),
  ZFACE(0,124,176,0,120,-1,1,0xc0cfcbff),
  ZFACE(0,52,124,94,120,-1,1,0xc0cfcbff)
};
#undef SLAB
#undef ZFACE
#undef DECK

static const struct face cooling_doors[] = {
  {MAP_MATERIAL("door"), {-1,0,0}, {{0,0,-108},{0,94,-108},{0,94,-36},{0,0,-36}},
   0xd4d0bbff, UINT32_MAX, 0},
  {MAP_MATERIAL("door"), {0,0,-1}, {{-124,0,0},{-124,94,0},{-52,94,0},{-52,0,0}},
   0xc3d7caff, UINT32_MAX, 0},
  {MAP_MATERIAL("door"), {-1,0,0}, {{0,0,36},{0,94,36},{0,94,108},{0,0,108}},
   0xd3c2b1ff, UINT32_MAX, 0},
  {MAP_MATERIAL("door"), {0,0,-1}, {{52,0,0},{52,94,0},{124,94,0},{124,0,0}},
   0xc3d7caff, UINT32_MAX, 0}
};

static const struct map_fixture cooling_fixtures[] = {
  {-166,0,-136,-132,46,-89, MAP_MATERIAL("console"), 0xc1d8d7ff, 0},
  {-164,0,97,-127,64,136, MAP_MATERIAL("rack"), 0xd8c7aeff, 2},
  {128,0,98,164,66,136, MAP_MATERIAL("rack"), 0xc4d7d5ff, 3},
  {130,0,-136,160,50,-91, MAP_MATERIAL("console"), 0xcde5d7ff, 1}
};

static const struct entity cooling_entities[] = {
  {0, {{"classname", "worldspawn"},
       {"EntryRadio", "Dispatch: Check Cooling Exchange for the shift supervisor."}}},
  {-1, {{"classname", "cell"}, {"targetname", "inspection"}, {"cell_index", "0"},
        {"origin", "-88 40 -72"}, {"NoiseLevel", "0"}, {"SoundEnvironment", "field_office"}}},
  {-1, {{"classname", "cell"}, {"targetname", "monitoring"}, {"cell_index", "1"},
        {"origin", "88 40 -72"}, {"NoiseLevel", "4"}, {"SoundEnvironment", "field_hall"}}},
  {-1, {{"classname", "cell"}, {"targetname", "return"}, {"cell_index", "2"},
        {"origin", "-88 40 72"}, {"NoiseLevel", "2"}, {"SoundEnvironment", "field_dry"}}},
  {-1, {{"classname", "cell"}, {"targetname", "circulation"}, {"cell_index", "3"},
        {"origin", "88 40 72"}, {"NoiseLevel", "2"}, {"SoundEnvironment", "field_service"}}},
  {1, {{"classname", "Door"}, {"origin", "0 0 -108"}, {"origin2", "0 0 -36"},
       {"MaxAngle", "90"}}},
  {2, {{"classname", "Door"}, {"origin", "-124 0 0"}, {"origin2", "-52 0 0"},
       {"MaxAngle", "90"}}},
  {3, {{"classname", "Door"}, {"origin", "0 0 36"}, {"origin2", "0 0 108"},
       {"MaxAngle", "90"}}},
  {4, {{"classname", "Door"}, {"origin", "52 0 0"}, {"origin2", "124 0 0"},
       {"MaxAngle", "90"}}},
  {-1, {{"classname", "swt_start"}, {"origin", "-88 0 -102"}, {"angle", "90"},
        {"EntryPort", "0"}, {"Position", "0"}}},
  COOP_START("-143 0 -25", "0"),
  COOP_START("-104 0 -25", "0"),
  COOP_START("-56 0 -25", "0"),
  COOP_START("-24 0 -25", "0"),
  COOP_START("-142 0 -59", "0"),
  COOP_START("-103 0 -60", "0"),
  COOP_START("-64 0 -60", "0"),
  COOP_START("-25 0 -63", "0"),
  COOP_START("-33 0 -108", "0"),
  {-1, {{"classname", "char_start"}, {"origin", "95 0 -108"}, {"angle", "90"},
        {"targetname", "Shift supervisor"}, {"Type", "2"}, {"Friendly", "1"}}}
};
#endif
