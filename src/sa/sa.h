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

#define SWAT3_SA_MAX_CELLS   64
#define SWAT3_SA_MAX_PORTALS 128
#define SWAT3_SA_MAX_DOORS   64
#define SWAT3_SA_MAX_VOICES  16

struct swat3_sa_cell {
  char name[32];
  struct swat3_vec3 center;
  struct swat3_vec3 bmin, bmax;
  float light_level; /* 0.0 dark .. 1.0 bright */
  float noise_db;    /* ambient masking floor */
  float reverb;      /* 0.0 dry .. 0.85 large room */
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
  int hops;
  struct swat3_vec3 arrival_dir; /* unit vector toward portal/source (SA-P07) */
};

struct swat3_sa_voice {
  uint64_t generation; /* Changes on every slot reuse, including voice stealing. */
  int active;
  int loop;
  const int16_t *pcm;
  size_t nsamples;
  size_t cursor;
  float gain_l, gain_r;
  float lowpass_cutoff;
  float lp_state_l, lp_state_r;
  float reverb_send;
};

struct swat3_sa_world {
  int ncells;
  struct swat3_sa_cell cells[SWAT3_SA_MAX_CELLS];
  int nportals;
  struct swat3_sa_portal portals[SWAT3_SA_MAX_PORTALS];
  uint8_t door_tracked[SWAT3_SA_MAX_DOORS];
  float door_open[SWAT3_SA_MAX_DOORS];
  struct swat3_sa_voice voices[SWAT3_SA_MAX_VOICES];
  float rev_buf[4096];
  size_t rev_pos;
};

void swat3_sa_init(struct swat3_sa_world *sa);
void swat3_sa_build_from_scn(struct swat3_sa_world *sa, const struct swat3_scn *scn);
int swat3_sa_add_cell(struct swat3_sa_world *sa, const char *name,
                      struct swat3_vec3 bmin, struct swat3_vec3 bmax,
                      float light_level, float noise_db, float reverb);
int swat3_sa_add_portal(struct swat3_sa_world *sa, int cell_a, int cell_b,
                        int door_idx, float open_fraction, struct swat3_vec3 pos);
void swat3_sa_set_door_open(struct swat3_sa_world *sa, int door_idx,
                            float open_fraction);

int swat3_sa_cell_at(const struct swat3_sa_world *sa, struct swat3_vec3 pos);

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
void swat3_sa_mix_stereo(struct swat3_sa_world *sa, int16_t *out_lr,
                         size_t frames);

#endif
