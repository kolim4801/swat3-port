/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_SHARED_GEAR_MODELS_H
#define SWAT3_SHARED_GEAR_MODELS_H

/* Closed low-poly shapes with cosmetic panels and paint. Coordinates are
 * for the in-game camera and shared character rig. */
static const struct part carbine[] = {
  PART(ROOT,SHELL,0,0,-9,1,1.10f,1.35f,1.25f,1.45f),
  PART(ROOT,TRIM,0,.20f,-15,-8,.62f,.66f,.97f,.92f),
  PART(ROOT,SOLE,0,-.33f,-17,-14.4f,.52f,.53f,.69f,.61f),
  PART(ROOT,TRIM,0,-.38f,.8f,5,.89f,.93f,1.23f,1.03f),
  PART(ROOT,SOLE,0,-1.60f,-5,-1,.8f,.95f,.8f,1.10f),
  PART(ROOT,TRIM,0,1.46f,-6.5f,-2,.37f,.34f,.40f,.35f),
  PART(ROOT,VISOR,0,1.85f,-4,-3.3f,.53f,.42f,.53f,.42f),
  PART(ROOT,ACCENT,.96f,.25f,-7,-3,.22f,.12f,.23f,.12f),
  PART(ROOT,ACCENT,-.96f,.25f,-7,-3,.22f,.12f,.23f,.12f),
};
static const struct part compact[] = {
  PART(ROOT,SHELL,0,-.07f,-7,2,1.22f,1.35f,1.36f,1.43f),
  PART(ROOT,TRIM,0,.21f,-10,-6,.55f,.54f,.97f,1.07f),
  PART(ROOT,SOLE,0,-1.65f,-4,-.7f,.83f,1.17f,.78f,1.18f),
  PART(ROOT,TRIM,0,1.34f,-8.3f,-7,.40f,.34f,.47f,.36f),
  PART(ROOT,TRIM,0,1.42f,-1.9f,-.8f,.56f,.45f,.52f,.44f),
  PART(ROOT,ACCENT,0,.84f,-7.4f,-5.4f,1.24f,.25f,1.24f,.25f),
};
static const struct part quiet[] = {
  PART(ROOT,SHELL,0,0,-6.8f,2,1.20f,1.3f,1.34f,1.38f),
  PART(ROOT,TRIM,0,.24f,-10,-6.5f,.79f,.70f,1.02f,.96f),
  PART(ROOT,SOLE,0,.24f,-17,-9,.94f,.94f,.94f,.94f),
  PART(ROOT,TRIM,0,.24f,-17.15f,-16.6f,.83f,.83f,.98f,.98f),
  PART(ROOT,ACCENT,0,.24f,-11,-10.4f,.99f,.99f,1.0f,1.0f),
  PART(ROOT,SOLE,0,-1.67f,-4.2f,-.7f,.85f,1.15f,.86f,1.15f),
  PART(ROOT,VISOR,0,1.41f,-6,-3,.36f,.38f,.41f,.38f),
};
static const struct part heavy[] = {
  PART(ROOT,SHELL,0,0,-10,2,1.2f,1.25f,1.35f,1.42f),
  PART(ROOT,TRIM,0,.40f,-18,-10,.72f,.74f,.86f,.83f),
  PART(ROOT,SOLE,0,-.38f,.5f,5.3f,.92f,1.18f,1.38f,1.09f),
  PART(ROOT,SOLE,0,-.86f,-14,-8.6f,1.15f,.91f,1.22f,.92f),
  PART(ROOT,ACCENT,0,-.81f,-13,-12.2f,1.22f,.95f,1.22f,.95f),
  PART(ROOT,TRIM,0,1.25f,-17,-16.1f,.26f,.24f,.32f,.27f),
  PART(ROOT,TRIM,0,1.43f,-3,-1.1f,.56f,.39f,.54f,.38f),
};
static const struct part sidearm[] = {
  PART(ROOT,SHELL,0,.53f,-7,1,.7f,.66f,.83f,.73f),
  PART(ROOT,TRIM,0,-.05f,-6,1.1f,.56f,.52f,.72f,.55f),
  PART(ROOT,SOLE,0,-1.53f,-1.85f,.6f,.71f,1.01f,.81f,1.15f),
  PART(ROOT,ACCENT,0,1.0f,-6.5f,-5.9f,.42f,.18f,.45f,.19f),
  PART(ROOT,TRIM,0,1.18f,-1.5f,-.6f,.44f,.30f,.44f,.30f),
};

static const struct {
  const char *name;
  const struct part *parts;
  size_t count;
} gear[] = {
  {"carbine", carbine, COUNT(carbine)}, {"compact", compact, COUNT(compact)},
  {"quiet", quiet, COUNT(quiet)}, {"heavy", heavy, COUNT(heavy)},
  {"sidearm", sidearm, COUNT(sidearm)},
};
#endif
