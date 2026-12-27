/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wave 9 parity tests (PAR-D13, PAR-H10, PAR-V3):
 * - Sprites.dat / EFFECTS.DAT animated sprites, blood toggle, detonation VFX bursts
 * - Lightmap toggle, brightness gamma LUT, quadratic dynamic point lights
 * - Software-vs-GLES2 parity and cache invalidation; D-009 snapshot/replay invariance */
#define _POSIX_C_SOURCE 200809L
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/replay.h"
#include "core/settings.h"
#include "render/decals.h"
#include "render/gpu_world.h"
#include "render/raster3d.h"
#include "sim/ballistics.h"
#include "sim/items.h"
#include "sim/sim.h"
#include "ui/ui.h"
#include "vfs/vfs.h"

_Static_assert(sizeof(struct swat3_sim_snapshot) ==
               99768u + sizeof(struct swat3_mp_state) + sizeof(struct swat3_world_entities_snap) +
                   sizeof(struct swat3_tac_snap),
               "snapshot size with MP, AI, world entities, and tactical graph state");
_Static_assert(sizeof(struct swat3_npc) == 1252u, "npc size unchanged");

#define CHECK(x) do { \
  if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
    return 1; \
  } \
} while (0)

static void put32(uint8_t *b, uint32_t v)
{
  for (int i = 0; i < 4; i++)
    b[i] = (uint8_t)(v >> (8 * i));
}

static void put16(uint8_t *b, uint16_t v)
{
  b[0] = (uint8_t)(v & 0xffu);
  b[1] = (uint8_t)(v >> 8);
}

static uint64_t sim_digest(const struct swat3_sim *sim)
{
  struct swat3_replay r;
  swat3_replay_init(&r);
  swat3_sim_mix_replay(sim, &r);
  return swat3_replay_digest(&r);
}

static uint8_t *make_zip_entry(const char *name, const void *data, size_t len, size_t *out_sz)
{
  size_t nl = strlen(name), cd = 30 + nl + len, total = cd + 46 + nl + 22;
  uint8_t *b = calloc(1, total);
  if (!b) return NULL;
  put32(b, 0x04034b50); b[4] = 20;
  put32(b + 18, (uint32_t)len); put32(b + 22, (uint32_t)len);
  b[26] = (uint8_t)nl;
  memcpy(b + 30, name, nl);
  memcpy(b + 30 + nl, data, len);
  put32(b + cd, 0x02014b50);
  put32(b + cd + 20, (uint32_t)len); put32(b + cd + 24, (uint32_t)len);
  b[cd + 28] = (uint8_t)nl;
  memcpy(b + cd + 46, name, nl);
  size_t end = cd + 46 + nl;
  put32(b + end, 0x06054b50);
  b[end + 8] = b[end + 10] = 1;
  put32(b + end + 12, (uint32_t)(46 + nl));
  put32(b + end + 16, (uint32_t)cd);
  *out_sz = total;
  return b;
}

static int mount_entry(struct swat3_vfs *v, const char *label, const char *name,
                       const void *data, size_t len)
{
  size_t total = 0;
  uint8_t *z = make_zip_entry(name, data, len, &total);
  CHECK(z);
  int rc = swat3_vfs_mount_zip_mem(v, z, total, label);
  free(z);
  CHECK(rc == 0);
  return 0;
}

static int mount_bmp24(struct swat3_vfs *v, const char *vpath, uint8_t r, uint8_t g, uint8_t b)
{
  enum { W = 8, H = 8 };
  uint8_t bmp[54 + W * H * 3];
  memset(bmp, 0, sizeof bmp);
  bmp[0] = 'B'; bmp[1] = 'M';
  put32(bmp + 2, (uint32_t)sizeof bmp);
  put32(bmp + 10, 54);
  put32(bmp + 14, 40);
  put32(bmp + 18, W); put32(bmp + 22, H);
  put16(bmp + 26, 1); put16(bmp + 28, 24);
  for (int i = 0; i < W * H; i++) {
    bmp[54 + i * 3 + 0] = b;
    bmp[54 + i * 3 + 1] = g;
    bmp[54 + i * 3 + 2] = r;
  }
  return mount_entry(v, vpath, vpath, bmp, sizeof bmp);
}

static struct swat3_vfs *build_vfx_vfs(void)
{
  struct swat3_vfs *v = swat3_vfs_create();
  if (!v) return NULL;
  static const char sprites_dat[] =
    "Sprites\n{\n"
    "  bleed_sm       blood      2 facing 0.1 0 10 10 0 255 blend\n"
    "  blood_drop_sm0 bdrop      2 facing 0.1 0 10 10 0 250 normal\n"
    "  bullet_med     bmark      1 facing 0.2 0  8  8 0 255 blend\n"
    "  semtex_blast   sblast     1 facing 0   0 36 36 0 255 blend\n"
    "  semtex_smoke   ssmoke     2 facing 0.1 0 32 32 0 255 add\n"
    "  fb_blast       fblast     1 facing 0   0 40 40 0 255 blend\n"
    "  fb_smoke       fsmoke     2 facing 0.1 0 36 36 0 255 add\n"
    "  fb_spark2      fspark     2 facing 0.1 1 12 12 0 250 add\n"
    "  cs_smoke       csmoke     2 facing 0.1 0 48 48 0 255 add\n"
    "  gas_smoke      gsmoke     2 facing 0.1 0 48 48 0 255 add\n"
    "  bullet_spark   bspark     2 facing 0.1 1  8  8 0 250 add\n"
    "  smokepuff      puff       1 facing 0   0  8  8 0 255 add\n"
    "  gun_flashA     gflash     1 xform  0   0  6  6 0 250 add\n"
    "  corona_small   corona_tex 1 facing 0   0 20 20 0 250 corona\n"
    "}\n";
  static const char effects_dat[] =
    "Effects\n{\n"
    "  csg_smoke     SmokeEffect (sprite=cs_smoke,range=1,speed=2,duration=30)\n"
    "  sem_smoke     SpriteExp   (sprite=semtex_smoke,count=3)\n"
    "  sem_blast     DecalEffect (sprite=semtex_blast,depth=24.0)\n"
    "}\n";
  if (mount_entry(v, "sprites", "SWATDATA/Data/Global/Sprites.dat",
                  sprites_dat, sizeof sprites_dat - 1)) return NULL;
  if (mount_entry(v, "effects", "SWATDATA/Data/Global/Effects.dat",
                  effects_dat, sizeof effects_dat - 1)) return NULL;

  static const struct { const char *p; uint8_t r, g, b; } imgs[] = {
    {"blood0.bmp",      200,  16,  16}, {"blood1.bmp",      140,  10,  10},
    {"bdrop0.bmp",      220,  20,  20}, {"bdrop1.bmp",      150,  15,  15},
    {"bmark.bmp",        40,  40,  42}, {"sblast.bmp",       32,  30,  28},
    {"ssmoke0.bmp",     160, 140, 120}, {"ssmoke1.bmp",     110, 100,  90},
    {"fblast.bmp",       28,  28,  30}, {"fsmoke0.bmp",     210, 210, 220},
    {"fsmoke1.bmp",     140, 140, 150}, {"fspark0.bmp",     240, 190,  60},
    {"fspark1.bmp",     200, 120,  40}, {"csmoke0.bmp",     120, 190, 130},
    {"csmoke1.bmp",      90, 150, 100}, {"gsmoke0.bmp",     110, 180, 120},
    {"gsmoke1.bmp",      80, 140,  90}, {"bspark0.bmp",     240, 200,  70},
    {"bspark1.bmp",     200, 140,  50}, {"puff.bmp",        150, 150, 150},
    {"gflash.bmp",      240, 160,  50}, {"corona_tex.bmp",   40, 220,  80},
    {"9mm_blastB.bmp",  245, 200,  80}
  };
  for (size_t i = 0; i < sizeof imgs / sizeof imgs[0]; i++) {
    char vp[96];
    snprintf(vp, sizeof vp, "SWATDATA/Textures/GlobalSprites/%s", imgs[i].p);
    if (mount_bmp24(v, vp, imgs[i].r, imgs[i].g, imgs[i].b))
      return NULL;
  }
  /* The retail impact table can resolve a base name with both formats present. */
  const char *const impact_bmp = "SWATDATA/Textures/GlobalDecals/bmark.bmp";
  const char *const impact_tga = "SWATDATA/Textures/GlobalDecals/bmark.tga";
  const uint8_t tga[] = {
    0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 32, 0x28,
    80, 60, 120, 255
  };
  if (mount_bmp24(v, impact_bmp, 40, 40, 42) ||
      mount_entry(v, impact_tga, impact_tga, tga, sizeof tga))
    return NULL;
  return v;
}

static size_t count_red_pixels(const uint32_t *fb, unsigned w, unsigned h)
{
  size_t hits = 0;
  for (size_t i = 0; i < (size_t)w * h; i++) {
    unsigned r = (fb[i] >> 24) & 0xffu;
    unsigned g = (fb[i] >> 16) & 0xffu;
    unsigned b = (fb[i] >> 8) & 0xffu;
    if (r >= 150u && g <= 60u && b <= 60u)
      hits++;
  }
  return hits;
}

static int test_vfx_blood_toggle_and_replay(void)
{
  struct swat3_vfs *v = build_vfx_vfs();
  CHECK(v);
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));

  /* Verify SmokeEffect and SpriteExp aliases + frame progression over time. */
  struct swat3_tex_cache *tc = calloc(1, sizeof *tc);
  CHECK(tc);
  swat3_tex_cache_init(tc, v);
  struct swat3_decal_material f0 = {0}, f1 = {0};
  CHECK(swat3_decal_sprite_frame(tc, "", 1u, "csg_smoke", 0.0, &f0) && f0.additive);
  CHECK(swat3_decal_sprite_frame(tc, "", 1u, "csg_smoke", 0.15, &f1) && f1.image != f0.image);
  CHECK(swat3_decal_sprite_frame(tc, "", 1u, "sem_smoke", 0.0, &f0));
  CHECK(swat3_decal_sprite_frame(tc, "", 1u, "corona_small", 0.0, &f0) && f0.additive);
  CHECK(swat3_decal_material(tc, "", 1u, "sem_blast", &f0) && f0.image != NULL);
  CHECK(swat3_tex_cache_get_asset(tc, NULL, "SWATDATA/Textures/GlobalDecals/bmark.tga", 1));
  const struct swat3_image *impact_bmp =
      swat3_tex_cache_get_asset(tc, NULL, "SWATDATA/Textures/GlobalDecals/bmark.bmp", 1);
  CHECK(impact_bmp && swat3_decal_material(tc, "", 1u, "bullet_med", &f0) && f0.image == impact_bmp);

  sim->player.pos = (struct swat3_vec3){0.f, 0.f, 0.f};
  sim->player.yaw_rad = 0.f;
  uint64_t digest_before = sim_digest(sim);

  /* Place blood decal + blood spray directly in front of camera, plus bullet/smoke VFX. */
  swat3_ballistics_push_decal(sim, "bleed_sm", SWAT3_MAT_DEFAULT, 0,
                              (struct swat3_vec3){55.f, 52.f, 0.f},
                              (struct swat3_vec3){-1.f, 0.f, 0.f});
  swat3_sim_push_vfx(sim, SWAT3_VFX_BLOOD_SPRAY, "blood_drop_sm0",
                     (struct swat3_vec3){52.f, 58.f, 0.f},
                     (struct swat3_vec3){-1.f, 0.f, 0.f}, 14.f, 10u);
  swat3_ballistics_push_decal(sim, "bullet_med", SWAT3_MAT_WOOD, 0,
                              (struct swat3_vec3){60.f, 54.f, 22.f},
                              (struct swat3_vec3){-1.f, 0.f, 0.f});
  CHECK(sim_digest(sim) == digest_before);
  swat3_items_spawn_gas(sim, (struct swat3_vec3){90.f, 0.f, -25.f});
  CHECK(sim->nvfx >= 2u);

  /* Presentation VFX and decals must never alter canonical D-009 replay digest. */
  const uint64_t digest_after_gas = sim_digest(sim);
  swat3_sim_push_vfx(sim, SWAT3_VFX_FLASHBANG, "fb_smoke",
                     (struct swat3_vec3){90.f, 0.f, -25.f},
                     (struct swat3_vec3){0.f, 1.f, 0.f}, 120.f, 36u);
  CHECK(sim_digest(sim) == digest_after_gas);

  struct swat3_ui ui;
  struct swat3_settings st;
  struct swat3_canvas c = {0};
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  ui.screen = SWAT3_UI_IN_GAME;
  CHECK(!swat3_canvas_init(&c, 480, 320));

  st.blood = 1;
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, tc, NULL);
  const size_t red_on = count_red_pixels(c.fb, c.w, c.h);

  st.blood = 0;
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, tc, NULL);
  const size_t red_off = count_red_pixels(c.fb, c.w, c.h);
  CHECK(red_on > 20u && red_off == 0u);

  swat3_canvas_free(&c);
  swat3_tex_cache_free(tc);
  free(tc);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int mean_luma(const uint32_t *fb, unsigned w, unsigned h)
{
  uint64_t sum = 0;
  const size_t n = (size_t)w * h;
  for (size_t i = 0; i < n; i++) {
    uint32_t px = fb[i];
    sum += ((px >> 24) & 0xffu) + ((px >> 16) & 0xffu) + ((px >> 8) & 0xffu);
  }
  return (int)(sum / (n * 3u));
}

static int test_gas_fallback_fade(void)
{
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && !swat3_sim_init(sim, NULL) && !swat3_sim_load_mission(sim, "synthetic"));
  sim->player.pos = (struct swat3_vec3){0.f, 0.f, 0.f};
  sim->player.yaw_rad = 0.f;

  struct swat3_ui ui;
  struct swat3_settings st;
  struct swat3_canvas c = {0};
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  ui.screen = SWAT3_UI_IN_GAME;
  CHECK(!swat3_canvas_init(&c, 160, 120));
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, NULL, NULL);
  const int clear = mean_luma(c.fb, c.w, c.h);

  sim->gas_clouds[0] = (struct swat3_gas_cloud){
    .active = 1, .pos = {90.f, 30.f, 0.f}, .radius = 100.f, .ticks_left = 45
  };
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, NULL, NULL);
  const int full = mean_luma(c.fb, c.w, c.h);
  sim->gas_clouds[0].ticks_left = 12;
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, NULL, NULL);
  const int fading = mean_luma(c.fb, c.w, c.h);
  sim->gas_clouds[0].ticks_left = 1;
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, NULL, NULL);
  const int last = mean_luma(c.fb, c.w, c.h);
  swat3_canvas_free(&c);
  swat3_sim_shutdown(sim);
  free(sim);

  CHECK(full > fading && fading > last && last <= clear + 1);
  return 0;
}

static int test_flash_blind_recovery(void)
{
  struct swat3_canvas c = {0};
  const struct swat3_scn scene = {0};
  struct swat3_camera cam = {.fov_y_deg = 70.f};
  CHECK(!swat3_canvas_init(&c, 8, 8));

  swat3_canvas_draw_scn_opaque(&c, &cam, &scene, NULL, 0, NULL);
  const unsigned clear_r = c.fb[0] >> 24;
  cam.flash_blind = 0.021f;
  swat3_canvas_draw_scn_opaque(&c, &cam, &scene, NULL, 0, NULL);
  const unsigned before_r = c.fb[0] >> 24;
  cam.flash_blind = 0.019f;
  swat3_canvas_draw_scn_opaque(&c, &cam, &scene, NULL, 0, NULL);
  const unsigned after_r = c.fb[0] >> 24;
  swat3_canvas_free(&c);

  CHECK(after_r > clear_r);
  CHECK(before_r >= after_r && before_r - after_r <= 1u);
  return 0;
}

static int test_lighting_dlights_brightness_and_gpu_parity(void)
{
  struct swat3_canvas c = {0};
  struct swat3_tex_cache *tc = calloc(1, sizeof *tc);
  CHECK(tc && !swat3_canvas_init(&c, 160, 120));
  swat3_tex_cache_init(tc, NULL);
  const struct swat3_image *white = swat3_tex_cache_get_world(tc, "whitewall");
  CHECK(white && white->px);
  for (unsigned i = 0; i < white->w * white->h; i++)
    white->px[i] = 0xffffffffu;

  struct swat3_vec3 verts[] = {{30,-18,18}, {30,-18,-18}, {30,18,-18}, {30,18,18}};
  struct swat3_vec2 uvs[] = {{0,0}, {1,0}, {1,1}, {0,1}};
  uint32_t indices[] = {0, 1, 2, 3};
  const uint8_t dark_lm[] = {32, 32, 32};
  struct swat3_scn_poly poly = {
    .tex_name = "whitewall", .num_verts = 4, .alpha = 255,
    .lightmap_rgb = dark_lm, .lmap_w = 1, .lmap_h = 1, .tex_w = 64, .tex_h = 64
  };
  struct swat3_scn scene = {
    .npolys = 1, .polys = &poly, .nverts = 4, .verts = verts,
    .ncorners = 4, .indices = indices, .uvs = uvs
  };
  const size_t mid = (c.h / 2u) * c.w + (c.w / 2u);

  /* 1. Brightness gamma LUT identity, brighten, and darken. */
  swat3_canvas_clear(&c, 0x808080ffu);
  swat3_canvas_apply_brightness(&c, 0);
  CHECK(c.fb[mid] == 0x808080ffu);
  swat3_canvas_apply_brightness(&c, 35);
  int bright_r = (int)((c.fb[mid] >> 24) & 0xffu);
  CHECK(bright_r > 0x80 && (c.fb[mid] & 0xffu) == 0xffu);
  swat3_canvas_clear(&c, 0x808080ffu);
  swat3_canvas_apply_brightness(&c, -35);
  int dark_r = (int)((c.fb[mid] >> 24) & 0xffu);
  CHECK(dark_r < 0x80 && (c.fb[mid] & 0xffu) == 0xffu);

  /* 2. Lightmap toggle and dynamic point light in software + optional GLES2 parity. */
  struct swat3_gpu_world *gpu = swat3_gpu_world_create(c.w, c.h);
  struct swat3_camera cam_lm = {.fov_y_deg = 70.f};
  struct swat3_camera cam_nolm = {.fov_y_deg = 70.f, .disable_lightmaps = 1};
  struct swat3_camera cam_dl = {
    .fov_y_deg = 70.f,
    .ndlights = 1u,
    .dlights = {{{24.f, 0.f, 0.f}, 60.f, 0.8f, 0.25f, 0.1f}}
  };

  uint32_t px_lm[2] = {0}, px_nolm[2] = {0}, px_dl[2] = {0};
  uint64_t renders_before = gpu ? swat3_gpu_world_render_count(gpu) : 0u;
  for (unsigned use_gpu = 0; use_gpu <= (gpu != NULL); use_gpu++) {
    c.gpu_world = use_gpu ? gpu : NULL;
    c.gpu_revision = 1u;

    swat3_canvas_draw_scn(&c, &cam_lm, &scene, NULL, 0, tc);
    px_lm[use_gpu] = c.fb[mid];

    swat3_canvas_draw_scn(&c, &cam_nolm, &scene, NULL, 0, tc);
    px_nolm[use_gpu] = c.fb[mid];

    swat3_canvas_draw_scn(&c, &cam_dl, &scene, NULL, 0, tc);
    px_dl[use_gpu] = c.fb[mid];
  }
  c.gpu_world = NULL;

  /* Lightmaps on (32) vs off (~255). */
  CHECK(((px_lm[0] >> 24) & 0xffu) < 48u);
  CHECK(((px_nolm[0] >> 24) & 0xffu) > 200u);
  /* Dynamic warm light strongly raises R > G > B on the dark wall. */
  unsigned dl_r = (px_dl[0] >> 24) & 0xffu;
  unsigned dl_g = (px_dl[0] >> 16) & 0xffu;
  unsigned dl_b = (px_dl[0] >> 8) & 0xffu;
  CHECK(dl_r > 150u && dl_r > dl_g + 40u && dl_g > dl_b + 10u);

  if (gpu) {
    CHECK(swat3_gpu_world_render_count(gpu) >= renders_before + 3u);
    const uint32_t *const soft[] = {&px_lm[0], &px_nolm[0], &px_dl[0]};
    const uint32_t *const gles[] = {&px_lm[1], &px_nolm[1], &px_dl[1]};
    for (size_t k = 0; k < 3u; k++) {
      for (unsigned sh = 8u; sh <= 24u; sh += 8u) {
        int s = (int)((*soft[k] >> sh) & 0xffu);
        int g = (int)((*gles[k] >> sh) & 0xffu);
        CHECK(abs(s - g) <= 4);
      }
    }
    swat3_gpu_world_destroy(gpu);
  }

  /* Verify mean luma shifts with world brightness on full scene render. */
  swat3_canvas_draw_scn(&c, &cam_dl, &scene, NULL, 0, tc);
  int l0 = mean_luma(c.fb, c.w, c.h);
  swat3_canvas_apply_brightness(&c, 40);
  int l_hi = mean_luma(c.fb, c.w, c.h);
  CHECK(l_hi > l0 + 10);

  /* 3. Verify 3D actor scene lightmap sampling responds to dark vs lit floors. */
  struct swat3_vec3 fl_verts[] = {{-40,0,-40}, {-40,0,40}, {40,0,40}, {40,0,-40}};
  struct swat3_plane fl_plane = {0.f, 1.f, 0.f, 0.f};
  const uint8_t bright_lm[] = {235, 220, 195};
  struct swat3_scn_poly fl_poly = {
    .tex_name = "whitewall", .num_verts = 4, .alpha = 255, .plane_idx = 0,
    .lightmap_rgb = dark_lm, .lmap_w = 1, .lmap_h = 1, .tex_w = 64, .tex_h = 64
  };
  struct swat3_scn fl_scn = {
    .npolys = 1, .polys = &fl_poly, .nplanes = 1, .planes = &fl_plane,
    .nverts = 4, .verts = fl_verts, .ncorners = 4, .indices = indices, .uvs = uvs
  };
  struct swat3_actor_light al_dark = {0}, al_bright = {0};
  swat3_scn_sample_actor_light(&fl_scn, (struct swat3_vec3){0.f, 0.f, 0.f}, 0, &al_dark);
  fl_poly.lightmap_rgb = bright_lm;
  swat3_scn_sample_actor_light(&fl_scn, (struct swat3_vec3){0.f, 0.f, 0.f}, 0, &al_bright);
  CHECK(al_dark.active && al_bright.active);
  CHECK(al_bright.amb_r + al_bright.dir_r > al_dark.amb_r + al_dark.dir_r + 120.f);

  swat3_canvas_free(&c);
  swat3_tex_cache_free(tc);
  free(tc);
  return 0;
}

static int test_owner_vfx_and_lighting(const char *root)
{
  struct swat3_vfs *v = swat3_vfs_create();
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(v && sim && !swat3_vfs_mount_gamedata(v, root));
  CHECK(!swat3_sim_init(sim, v) && !swat3_sim_load_mission(sim, "MissionA"));

  struct swat3_tex_cache *tc = calloc(1, sizeof *tc);
  CHECK(tc);
  swat3_tex_cache_init(tc, v);
  swat3_tex_cache_use_map(tc, "MissionA");

  static const char *const decals[] = {
    "bleed_sm", "bleed_lg", "blood_drop_sm0", "semtex_blast", "fb_blast"
  };
  for (size_t i = 0; i < sizeof decals / sizeof decals[0]; i++) {
    struct swat3_decal_material mat = {0};
    if (!swat3_decal_material(tc, "MissionA", sim->scene_generation, decals[i], &mat) || !mat.image) {
      fprintf(stderr, "Missing retail decal sprite '%s'\n", decals[i]);
      return 1;
    }
  }
  static const char *const sprites[] = {
    "semtex_smoke", "fb_smoke", "fb_spark2", "cs_smoke", "gas_smoke",
    "bullet_spark", "smokepuff", "gun_flashA", "gun_flashB", "corona_small"
  };
  for (size_t i = 0; i < sizeof sprites / sizeof sprites[0]; i++) {
    struct swat3_decal_material mat = {0};
    if (!swat3_decal_sprite_frame(tc, "MissionA", sim->scene_generation, sprites[i], 0.0, &mat) || !mat.image) {
      fprintf(stderr, "Missing retail animated sprite '%s'\n", sprites[i]);
      return 1;
    }
  }
  const struct swat3_image *blast =
      swat3_tex_cache_get_asset(tc, NULL, "SWATDATA/Textures/GlobalSprites/9mm_blastB.bmp", 1);
  CHECK(blast && blast->px);

  /* Render MissionA under lightmaps ON vs OFF and brightness +/-30. */
  struct swat3_canvas c = {0};
  CHECK(!swat3_canvas_init(&c, 320, 200));
  struct swat3_ui ui;
  struct swat3_settings st;
  swat3_ui_init(&ui);
  swat3_settings_defaults(&st);
  ui.screen = SWAT3_UI_IN_GAME;

  st.lightmaps = 1; st.brightness = 0;
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, tc, NULL);
  int lm_on_luma = mean_luma(c.fb, c.w, c.h);

  st.lightmaps = 0; st.brightness = 0;
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, tc, NULL);
  int lm_off_luma = mean_luma(c.fb, c.w, c.h);
  CHECK(lm_on_luma != lm_off_luma);

  st.lightmaps = 1; st.brightness = 30;
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, tc, NULL);
  int hi_luma = mean_luma(c.fb, c.w, c.h);
  st.brightness = -30;
  swat3_ui_render_world(&ui, sim, &st, &c, NULL, tc, NULL);
  int lo_luma = mean_luma(c.fb, c.w, c.h);
  CHECK(hi_luma > lm_on_luma && lm_on_luma > lo_luma);

  swat3_canvas_free(&c);
  swat3_tex_cache_free(tc);
  free(tc);
  swat3_sim_shutdown(sim);
  free(sim);
  swat3_vfs_destroy(v);
  return 0;
}

static int test_decal_multiply_and_door_attach(void)
{
  /* 1. SWAT3_DECAL_BLEND_MULTIPLY leaves white corners transparent and darkens center. */
  struct swat3_canvas c = {0};
  CHECK(!swat3_canvas_init(&c, 160u, 120u));
  swat3_canvas_clear(&c, 0x808080ffu);
  for (size_t p = 0; p < 160u * 120u; p++)
    c.zb[p] = 0.01f;

  uint32_t tex_px[16u * 16u];
  for (unsigned y = 0; y < 16u; y++) {
    for (unsigned x = 0; x < 16u; x++) {
      int center = (x >= 6u && x <= 9u && y >= 6u && y <= 9u);
      tex_px[y * 16u + x] = center ? 0x181818ffu : 0xffffffffu;
    }
  }
  struct swat3_image tex = { .w = 16u, .h = 16u, .px = tex_px };
  struct swat3_camera cam = { .fov_y_deg = 70.f };
  struct swat3_vtx3d quad[4] = {
    { .pos = { 40.f, -20.f,  20.f }, .u = 0.f, .v = 1.f, .rgba = 0xffffffffu },
    { .pos = { 40.f, -20.f, -20.f }, .u = 1.f, .v = 1.f, .rgba = 0xffffffffu },
    { .pos = { 40.f,  20.f, -20.f }, .u = 1.f, .v = 0.f, .rgba = 0xffffffffu },
    { .pos = { 40.f,  20.f,  20.f }, .u = 0.f, .v = 0.f, .rgba = 0xffffffffu },
  };
  swat3_canvas_draw_decal(&c, &cam, quad, &tex, 255u, SWAT3_DECAL_BLEND_MULTIPLY);

  uint32_t mid = c.fb[60u * 160u + 80u];
  uint32_t corner = c.fb[52u * 160u + 68u];
  CHECK(((corner >> 24) & 0xffu) >= 0x7cu);
  CHECK(((mid >> 24) & 0xffu) < 0x30u);
  swat3_canvas_free(&c);

  /* 2. swat3_ballistics_push_door_decal records local door coords that track open_deg. */
  struct swat3_sim *sim = calloc(1, sizeof *sim);
  CHECK(sim && swat3_sim_init(sim, NULL) == 0);
  sim->ndoors = 1u;
  sim->doors[0] = (struct swat3_door){
    .hinge = { 0.f, 0.f, 0.f },
    .latch = { 40.f, 0.f, 0.f },
    .open_deg = 60.f,
    .target_deg = 60.f,
    .max_deg = 90.f
  };
  const float rad = 60.f * (3.14159265f / 180.f);
  struct swat3_vec3 hit_w = { 20.f * cosf(rad), 44.f, 20.f * sinf(rad) };
  struct swat3_vec3 nrm_w = { -sinf(rad), 0.f, cosf(rad) };
  swat3_ballistics_push_door_decal(sim, 0, "woodshot_med", SWAT3_MAT_WOOD, 0, hit_w, nrm_w);
  CHECK(sim->ndecals == 1u && sim->decals[0].door_idx == 0);
  CHECK(fabsf(sim->decals[0].pos.x - 20.f) < 0.25f);
  CHECK(fabsf(sim->decals[0].pos.z) < 0.25f);
  CHECK(fabsf(sim->decals[0].normal.x) < 0.05f && sim->decals[0].normal.z > 0.95f);
  swat3_sim_shutdown(sim);
  free(sim);
  return 0;
}

int main(int argc, char **argv)
{
  int owner = argc > 1 && !strcmp(argv[1], "--owner");
  if (!owner) {
    CHECK(!test_flash_blind_recovery());
    CHECK(!test_vfx_blood_toggle_and_replay());
    CHECK(!test_gas_fallback_fade());
    CHECK(!test_lighting_dlights_brightness_and_gpu_parity());
    CHECK(!test_decal_multiply_and_door_attach());
    puts("test_vfx_lighting OK");
    return 0;
  }
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  if (!root || !*root) {
    puts("test_vfx_lighting --owner SKIP");
    return 77;
  }
  CHECK(!test_owner_vfx_and_lighting(root));
  puts("test_vfx_lighting --owner OK");
  return 0;
}
