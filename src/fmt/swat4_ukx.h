/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_ukx: clean-room UE2 SkeletalMesh (.ukx) loader and procedural poser. */
#ifndef SWAT3_FMT_SWAT4_UKX_H
#define SWAT3_FMT_SWAT4_UKX_H

#include "fmt/fmt.h"
#include "fmt/ue2pkg.h"

#include <stddef.h>
#include <stdint.h>

enum swat4_ukx_pose_kind {
  SWAT4_UKX_POSE_READY = 0,
  SWAT4_UKX_POSE_WALK = 1,
  SWAT4_UKX_POSE_CROUCH = 2,
  SWAT4_UKX_POSE_SURRENDER = 3,
  SWAT4_UKX_POSE_CUFFED = 4,
  SWAT4_UKX_POSE_PRONE = 5,
  SWAT4_UKX_POSE_STEALTH = 6,
  SWAT4_UKX_POSE_STEALTH_WALK = 7
};

struct swat4_ukx_attach_coord {
  int32_t bone_idx;
  float orig[3];
  float x[3];
  float y[3];
  float z[3];
  uint8_t valid;
};

struct swat4_ukx_sockets {
  float head_wq[4];
  float head_wp[3];
  float head_orig[3];
  float head_x[3], head_y[3], head_z[3];
  int has_head_coords;
  float grip_wq[4];
  float grip_wp[3];
  float wpn_orig[3];
  float wpn_x[3], wpn_y[3], wpn_z[3];
  int has_grip_q;
  int has_wpn_coords;
  struct swat3_vec3 r_hand_gsm;
  struct swat3_vec3 l_hand_gsm;
  int valid;
};

enum swat4_ukx_move_dir {
  SWAT4_UKX_DIR_NONE = 0,
  SWAT4_UKX_DIR_FWD = 1,
  SWAT4_UKX_DIR_BWD = 2,
  SWAT4_UKX_DIR_LEFT = 3,
  SWAT4_UKX_DIR_RIGHT = 4
};

struct swat4_ukx_mocap_params {
  int role;              /* 0=Officer, 1=Suspect, 2=Hostage, 3=Civilian */
  int state;             /* 0=Idle,1=Patrol,2=Alerted,3=Engaging,4=Surrender,5=Cuffed,6=Incap */
  int roe_dynamic;       /* 1=Dynamic, 0=Stealth */
  int low_ready;         /* 1=calm LowReady posture, 0=sighted AimCenter */
  int crouched;          /* 0/1 */
  int moving;            /* 0/1 */
  int running;           /* 0/1 */
  int cuffing;           /* 0/1 officer performing restraint */
  int limping;           /* 0/1 leg injury */
  int stunned;           /* 0/1 flashbang stun */
  int gassed;            /* 0/1 CS gas reaction */
  int tased;             /* 0/1 Taser reaction */
  int hit_dir;           /* 0=front, 1=right, 2=back, 3=left */
  int was_crouched;      /* 0/1 pre-incap crouch state */
  int was_complying;     /* 0/1 pre-incap surrender state */
  int hit_flinch;        /* 0/1 active non-lethal hit reaction */
  float hit_flinch_sec;  /* elapsed seconds since hit reaction */
  int reloading;         /* 0/1 reload overlay */
  float reload_sec;      /* elapsed seconds in reload */
  int firing;            /* 0/1 weapon recoil / firing pulse */
  float fire_sec;        /* elapsed seconds since shot */
  uint32_t variant_seed; /* deterministic per-NPC variant selector */
  enum swat4_ukx_move_dir move_dir;
  float stride_cycles;   /* continuous distance-locked stride cycle count */
  float idle_sec;        /* continuous idle time in seconds */
  float state_sec;       /* elapsed seconds in current state/action */
  float aim_pitch_rad;   /* vertical aim pitch in radians */
  const char *weapon_key;/* equipped weapon key ("m4", "mp5", "benelli", "1911", ...) */
};

struct swat4_ukx_pose_blend {
  uint8_t valid;
  uint8_t prev_state, cur_state;
  uint8_t prev_lo_loop, cur_lo_loop;
  uint8_t prev_up_loop, cur_up_loop;
  uint8_t prev_is_aim, cur_is_aim;
  uint8_t prev_low_ready, cur_low_ready;
  uint8_t prev_was_crouched, cur_was_crouched;
  uint8_t prev_was_complying, cur_was_complying;
  uint8_t prev_hit_dir, cur_hit_dir;
  uint32_t cur_variant_seed, prev_variant_seed;
  uint32_t active_sig;
  char prev_lo[40], cur_lo[40];
  char prev_up[40], cur_up[40];
  float prev_lo_frame, cur_lo_frame;
  float prev_up_frame, cur_up_frame;
  float prev_lo_fps, cur_lo_fps;
  float prev_up_fps, cur_up_fps;
  float prev_pitch, cur_pitch;
  float prev_state_sec, cur_state_sec;
  float blend_t;
  float blend_dur;
  uint8_t use_snap;
  uint16_t snap_nbones;
  float snap_lq[128][4];
  float snap_lp[128][3];
  double last_time_sec;
};

struct swat4_ukx_anim_seq;
struct swat4_ukx_anim_bone_table;
struct swat4_ukx_anim_set {
  struct swat4_ukx_anim_seq *seqs;
  size_t nseqs;
  struct swat4_ukx_anim_bone_table *bone_tables;
  size_t nbones_tables;
  uint8_t *blob;
  size_t blob_len;
};

struct swat4_ukx_bone {
  char name[40];
  float quat[4]; /* UE2 local bone quat x,y,z,w */
  float pos[3];  /* UE2 local bone pos */
  int32_t parent_idx;
};

struct swat4_ukx_infl {
  float weight;
  uint16_t pt_idx;
  uint16_t bone_idx;
};

struct swat4_ukx_wedge {
  uint16_t pt_idx;
  float u, v;
};

struct swat4_ukx_face {
  uint16_t w[3];
  uint16_t mat_idx;
};

struct swat4_ukx_mesh {
  struct swat4_ukx_bone *bones;
  size_t nbones;
  struct swat4_ukx_infl *infls;
  size_t ninfls;
  struct swat4_ukx_wedge *wedges;
  size_t nwedges;
  struct swat4_ukx_face *faces;
  size_t nfaces;
  struct swat3_vec3 *points; /* raw UE2 bind-pose positions */
  size_t npoints;
  uint8_t is_viewmodel;
  struct swat4_ukx_attach_coord sock_grip;    /* GripRhand */
  struct swat4_ukx_attach_coord sock_grip_sg; /* GripRhandSG */
  struct swat4_ukx_attach_coord sock_head;    /* HeadGear */
  struct swat3_gsm gsm;      /* static/bind-pose GSM ready for raster3d */
};

/* Load a USkeletalMesh from <install_root>/Content[Expansion]/Animations/<pkg_name>.ukx.
 * If mesh_name is NULL or not found, loads the first SkeletalMesh export in the package.
 * Set is_viewmodel=1 for FP_*.ukx first-person weapons, 0 for world characters. */
int swat4_ukx_load_mesh(const char *install_root,
                        const char *pkg_name,
                        const char *mesh_name,
                        int is_viewmodel,
                        struct swat4_ukx_mesh *out);

void swat4_ukx_free_mesh(struct swat4_ukx_mesh *m);

/* Evaluate a procedural Bip01 character pose and write transformed SWAT 3 inch
 * positions into out_pos[0..ukx->npoints-1] (without allocating).
 * Sets out_gsm to a shallow view of ukx->gsm using out_pos and updated bounds. */
int swat4_ukx_pose_gsm(const struct swat4_ukx_mesh *ukx,
                       enum swat4_ukx_pose_kind pose,
                       float walk_phase,
                       float aim_pitch_rad,
                       struct swat3_vec3 *out_pos,
                       size_t max_pos,
                       struct swat3_gsm *out_gsm);

int swat4_ukx_pose_gsm_ex(const struct swat4_ukx_mesh *ukx,
                          enum swat4_ukx_pose_kind pose,
                          float walk_phase,
                          float aim_pitch_rad,
                          struct swat3_vec3 *out_pos,
                          size_t max_pos,
                          struct swat3_gsm *out_gsm,
                          struct swat4_ukx_sockets *out_sockets);

/* Load motion-captured UE2 MeshAnimation sequences from <pkg_name>.ukx
 * (e.g. "SWATMaleAnimation" -> SWATmovement, SWATaimPoses, SWATfidgets,
 * SWATaction, SwatHostage). */
int swat4_ukx_load_anim_set(const char *install_root,
                            const char *pkg_name,
                            struct swat4_ukx_anim_set *out);
int swat4_ukx_load_fp_anim_set(const char *install_root,
                               const char *pkg_name,
                               struct swat4_ukx_anim_set *out);
void swat4_ukx_free_anim_set(struct swat4_ukx_anim_set *set);

int swat4_ukx_pose_mocap_gsm(const struct swat4_ukx_mesh *ukx,
                             const struct swat4_ukx_anim_set *anims,
                             const struct swat4_ukx_mocap_params *mp,
                             struct swat3_vec3 *out_pos,
                             size_t max_pos,
                             struct swat3_gsm *out_gsm,
                             struct swat4_ukx_sockets *out_sockets);

int swat4_ukx_pose_mocap_gsm_blended(const struct swat4_ukx_mesh *ukx,
                                     const struct swat4_ukx_anim_set *anims,
                                     const struct swat4_ukx_mocap_params *mp,
                                     double time_sec,
                                     struct swat4_ukx_pose_blend *blend,
                                     struct swat3_vec3 *out_pos,
                                     size_t max_pos,
                                     struct swat3_gsm *out_gsm,
                                     struct swat4_ukx_sockets *out_sockets);

int swat4_ukx_transform_head_gear(const struct swat3_gsm *gear_ue2,
                                  const struct swat4_ukx_sockets *sockets,
                                  const struct swat3_gsm *char_posed,
                                  struct swat3_vec3 *out_pos,
                                  size_t max_pos,
                                  struct swat3_gsm *out_gsm);

int swat4_ukx_transform_hand_weapon(const struct swat3_gsm *wpn_ue2,
                                    const struct swat4_ukx_sockets *sockets,
                                    float aim_pitch_rad,
                                    const struct swat3_gsm *char_posed,
                                    struct swat3_vec3 *out_pos,
                                    size_t max_pos,
                                    struct swat3_gsm *out_gsm);

int swat4_ukx_transform_floor_drop(const struct swat3_gsm *wpn_ue2,
                                   struct swat3_vec3 *out_pos,
                                   size_t max_pos,
                                   struct swat3_gsm *out_gsm);

int swat4_ukx_pose_fp_viewmodel(const struct swat4_ukx_mesh *hand_ukx,
                                const struct swat4_ukx_anim_set *hand_anims,
                                const struct swat4_ukx_mesh *wpn_ukx,
                                const char *weapon_key,
                                float time_sec, float bob_x, float bob_y,
                                float recoil_deg, int reload_active, int firing,
                                struct swat3_vec3 *out_hand_pos, size_t max_hand_pos,
                                struct swat3_gsm *out_hand_gsm,
                                struct swat3_vec3 *out_wpn_pos, size_t max_wpn_pos,
                                struct swat3_gsm *out_wpn_gsm,
                                struct swat3_vec3 *out_muzzle_cam);

#endif
