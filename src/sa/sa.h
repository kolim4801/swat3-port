/* SPDX-License-Identifier: GPL-3.0-or-later */
/* sa: Spatial Awareness — cell-and-portal acoustic propagation, occlusion,
 * light/sound AI perception, squad radio channel, and 16-voice mixer
 * (MASTER-PLAN §4.2, docs/plan/SA-PROBES.md SA-P01..SA-P10). */
#ifndef SWAT3_SA_H
#define SWAT3_SA_H

#include <stddef.h>
#include <stdint.h>

#include "fmt/fmt.h"

const char *swat3_sa_component(void);

enum swat3_sa_event_kind {
  SWAT3_SA_GUNSHOT_UNSUPPRESSED = 0,
  SWAT3_SA_GUNSHOT_SUPPRESSED,
  SWAT3_SA_BREACH_C2,
  SWAT3_SA_FLASHBANG,
  SWAT3_SA_SHOUT,
  SWAT3_SA_DOOR,
  SWAT3_SA_FOOTSTEP_RUN,
  SWAT3_SA_FOOTSTEP_STEALTH,
  SWAT3_SA_RADIO
};

enum swat3_sa_eax_preset {
  SWAT3_EAX_GENERIC = 0, SWAT3_EAX_OUTDOOR, SWAT3_EAX_SMALL_ROOM,
  SWAT3_EAX_BATHROOM, SWAT3_EAX_HALLWAY, SWAT3_EAX_WAREHOUSE,
  SWAT3_EAX_AUDITORIUM
};

#define SWAT3_SA_MAX_CELLS   96
#define SWAT3_SA_MAX_PORTALS 192
#define SWAT3_SA_ROUTE_STATES (2 * SWAT3_SA_MAX_PORTALS + 1)
/* The installed training map has 145 doors. Keep snapshots within 96 KiB. */
#define SWAT3_SA_MAX_DOORS   160
#define SWAT3_SA_MAX_VOICES  16
#define SWAT3_SA_FLOOR_GRID_DIM  48
#define SWAT3_SA_FLOOR_POLY_CAP 8192
#define SWAT3_SA_FLOOR_GRID_REFS 32768
#define SWAT3_SA_SIGHT_BLOCK_FACES 256
#define SWAT3_SA_MAX_SIGHT_BLOCKS  320
#define SWAT3_SA_SAMPLE_RATE 22050
#define SWAT3_SA_MAX_ECHOES 3
#define SWAT3_SA_ECHO_BUFFER (SWAT3_SA_SAMPLE_RATE * SWAT3_SA_MAX_ECHOES + 1)

struct swat3_sa_echo {
  uint16_t delay_frames;
  uint8_t count;
  float decay;
};

struct swat3_sa_cell {
  char name[32];
  int cell_index;
  struct swat3_vec3 center;
  struct swat3_vec3 bmin, bmax;
  float light_level; /* 0.0 dark .. 1.0 bright */
  float noise_db;    /* ambient masking floor */
  float quiet_noise_db;
  uint64_t noise_disabled_by;
  float reverb;      /* 0.0 dry .. 0.85 large room */
  const char *sound_environment; /* Borrowed from the scene. */
  const char *skybox_name; /* Borrowed from the scene. */
  uint8_t has_reverb_preset;
  uint8_t eax_preset;
  struct swat3_sa_echo echo;
};

struct swat3_sa_portal {
  int cell_a, cell_b;
  int door_idx;        /* -1 if permanently open archway, >=0 if linked to Door */
  float open_fraction; /* 0.0 closed .. 1.0 open */
  struct swat3_vec3 pos;
};

struct swat3_sa_hearing {
  int heard;
  float perceived_db;
  float lowpass_cutoff; /* 1.0 clear .. 0.12 heavily muffled */
  float reverb_mix;
  uint8_t eax_preset;
  struct swat3_sa_echo echo;
  int hops;
  struct swat3_vec3 arrival_dir; /* unit vector toward portal/source (SA-P07) */
  struct swat3_vec3 arrival_pos; /* last portal on route, or source when direct */
  int arrival_cell; /* sound source cell when routed via portals, or -1 when direct */
};

struct swat3_sa_voice {
  uint64_t generation; /* Changes on every slot reuse, including voice stealing. */
  int active;
  int loop;
  const int16_t *pcm;
  size_t nsamples;
  size_t cursor;
  float gain_l, gain_r;
  float mixed_gain_l, mixed_gain_r;
  float lowpass_cutoff;
  float lp_state_l, lp_state_r;
  float reverb_send;
  struct swat3_sa_echo echo;
};

struct swat3_sa_floor_poly {
  uint32_t polygon;
  float x0, z0, x1, z1;
  float y_min, y_max;
  float anchor_x, anchor_y, anchor_z;
  float nx, ny, nz;
  int16_t slot;
};

struct swat3_sa_door_panel {
  uint32_t model;
  float row_lower[2], row_upper[2];
  float bmin[3], bmax[3];
  uint8_t rows;
};

struct swat3_sa_sight_block {
  float lower[3], upper[3];
};

struct swat3_sa_world {
  uint64_t disarmed_devices;
  int ncells;
  struct swat3_sa_cell cells[SWAT3_SA_MAX_CELLS];
  int nportals;
  struct swat3_sa_portal portals[SWAT3_SA_MAX_PORTALS];
  /* Each portal contributes one directed edge to each room's ordered list.
   * One-based edge indices leave zero as the end-of-list marker. */
  uint16_t first_portal_edge[SWAT3_SA_MAX_CELLS];
  uint16_t last_portal_edge[SWAT3_SA_MAX_CELLS];
  uint16_t next_portal_edge[2 * SWAT3_SA_MAX_PORTALS + 1];
  /* Distance loss for pairs of portals that share a room, stored by pair. */
  float portal_pair_loss[SWAT3_SA_MAX_PORTALS * (SWAT3_SA_MAX_PORTALS - 1) / 2];
  /* Least possible remaining loss with fully open portals. */
  float route_min_loss[SWAT3_SA_MAX_CELLS][SWAT3_SA_ROUTE_STATES];
  uint8_t route_min_loss_valid;
  uint8_t door_tracked[SWAT3_SA_MAX_DOORS];
  float door_open[SWAT3_SA_MAX_DOORS];
  /* Scene-order indices share the same door IDs as tracked openings. */
  int nscene_doors;
  struct swat3_sa_door_panel door_panels[SWAT3_SA_MAX_DOORS];
  struct swat3_sa_voice voices[SWAT3_SA_MAX_VOICES];
  float rev_buf[4096];
  size_t rev_pos;
  float rev_ap1[2][256], rev_ap2[2][128];
  uint16_t rev_ap1_pos, rev_ap2_pos;
  float rev_damp_l, rev_damp_r, rev_wet_mix;
  uint8_t eax_active_preset;
  float eax_pre_delay_samples, eax_feedback, eax_damp, eax_er_gain, eax_tail_gain;
  float echo_buf[SWAT3_SA_ECHO_BUFFER];
  size_t echo_pos;
  int16_t index_to_slot[256];
  uint8_t slot_lut_valid;
  uint8_t floor_grid_valid;
  uint64_t floor_grid_hash;
  uint8_t has_inferred_portals;
  const struct swat3_scn *scene; /* Borrowed until this world is reset or rebuilt. */
  uint32_t floor_scn_npolys;
  const void *floor_scn_polys;
  float floor_gx0, floor_gz0, floor_gx1, floor_gz1;
  float floor_inv_dx, floor_inv_dz;
  uint32_t floor_poly_count;
  uint32_t floor_grid_off[SWAT3_SA_FLOOR_GRID_DIM * SWAT3_SA_FLOOR_GRID_DIM + 1];
  uint16_t floor_grid_refs[SWAT3_SA_FLOOR_GRID_REFS];
  struct swat3_sa_floor_poly floor_polys[SWAT3_SA_FLOOR_POLY_CAP];
  uint8_t sight_blocks_valid;
  uint32_t sight_scn_npolys;
  uint32_t sight_block_faces;
  const void *sight_scn_polys;
  struct swat3_sa_sight_block sight_blocks[SWAT3_SA_MAX_SIGHT_BLOCKS];
};

void swat3_sa_init(struct swat3_sa_world *sa);
void swat3_sa_build_from_scn(struct swat3_sa_world *sa, const struct swat3_scn *scn);
/* Apply valid SoundEnvironments rows in source order. Rooms without a
 * matching preset retain the previous mix. */
void swat3_sa_apply_sound_environments(struct swat3_sa_world *sa,
                                       const struct swat3_dat_table *table);
int swat3_sa_add_cell(struct swat3_sa_world *sa, const char *name,
                      struct swat3_vec3 bmin, struct swat3_vec3 bmax,
                      float light_level, float noise_db, float reverb);
int swat3_sa_add_portal(struct swat3_sa_world *sa, int cell_a, int cell_b,
                        int door_idx, float open_fraction, struct swat3_vec3 pos);
void swat3_sa_set_door_open(struct swat3_sa_world *sa, int door_idx,
                            float open_fraction);

int swat3_sa_cell_at(const struct swat3_sa_world *sa, struct swat3_vec3 pos);
int swat3_sa_perception_cell_at(const struct swat3_sa_world *sa, struct swat3_vec3 pos);
int swat3_sa_floor_cell_at(const struct swat3_sa_world *sa,
                           const struct swat3_scn *scn,
                           float x, float y_ref, float z);

/* Evaluate acoustic propagation from src_pos to listener_pos (SA-P01..SA-P07). */
void swat3_sa_propagate(const struct swat3_sa_world *sa,
                        enum swat3_sa_event_kind kind,
                        struct swat3_vec3 src_pos,
                        struct swat3_vec3 listener_pos,
                        int same_squad_radio,
                        struct swat3_sa_hearing *out);
void swat3_sa_propagate_adjusted(const struct swat3_sa_world *sa,
                                 enum swat3_sa_event_kind kind,
                                 struct swat3_vec3 source, struct swat3_vec3 listener,
                                 int same_squad_radio, float source_db_offset,
                                 struct swat3_sa_hearing *out);

/* Test a segment against opaque surfaces and current door panels. */
int swat3_sa_segment_clear(const struct swat3_sa_world *sa, const struct swat3_scn *scn,
                            struct swat3_vec3 from, struct swat3_vec3 to);
int swat3_sa_segment_clear_hint(const struct swat3_sa_world *sa, const struct swat3_scn *scn,
                                 struct swat3_vec3 from, struct swat3_vec3 to,
                                 uint32_t *io_blocker_poly);

/* Evaluate AI sight with light-level, closed-door & flashlight awareness (SA-P08). */
int swat3_sa_can_see(const struct swat3_sa_world *sa,
                     const struct swat3_scn *scn,
                     struct swat3_vec3 viewer_pos, float viewer_yaw_rad,
                     float fov_deg, struct swat3_vec3 target_pos,
                     int target_flashlight_on);

/* Trigger a spatialized 3D voice and mix stereo 16-bit PCM frames (SA-P10). */
int swat3_sa_trigger_voice(struct swat3_sa_world *sa,
                           const struct swat3_pcm *clip,
                           enum swat3_sa_event_kind kind,
                           struct swat3_vec3 src_pos,
                           struct swat3_vec3 listener_pos,
                           float listener_yaw_rad);
int swat3_sa_trigger_voice_in_world(struct swat3_sa_world *mixer,
                                    const struct swat3_sa_world *acoustics,
                                    const struct swat3_pcm *clip,
                                    enum swat3_sa_event_kind kind,
                                    struct swat3_vec3 src_pos,
                                    struct swat3_vec3 listener_pos,
                                    float listener_yaw_rad);
void swat3_sa_mix_stereo(struct swat3_sa_world *sa, int16_t *out_lr,
                         size_t frames);

#endif
