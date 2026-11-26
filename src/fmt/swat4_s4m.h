/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat4_s4m: clean-room SWAT 4 / Stetchkov .s4m & .usx scene, door & spawner loader. */
#ifndef SWAT3_FMT_SWAT4_S4M_H
#define SWAT3_FMT_SWAT4_S4M_H

#include "fmt/fmt.h"
#include "fmt/swat4_ini.h"
#include "fmt/ue2pkg.h"

#include <stddef.h>
#include <stdint.h>

#define SWAT4_UU_TO_INCHES (70.0f / 128.0f)

struct swat4_usx_section {
  char material_name[80];
  uint16_t first_index;
  uint16_t min_vertex;
  uint16_t max_vertex;
  uint16_t num_faces;
};

struct swat4_usx_mesh {
  struct swat3_vec3 bmin, bmax;
  struct swat4_usx_section *sections;
  size_t nsections;
  struct swat3_vec3 *pos;     /* raw UE2 object-space positions */
  struct swat3_vec3 *normal;  /* raw UE2 object-space normals */
  struct swat3_vec2 *uv;
  size_t nverts;
  uint16_t *indices;
  size_t nindices;
};

int swat4_usx_load_mesh(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                        struct swat4_usx_mesh *out);
void swat4_usx_free_mesh(struct swat4_usx_mesh *m);

enum swat4_spawner_kind {
  SWAT4_SPAWN_ENEMY = 0,
  SWAT4_SPAWN_HOSTAGE = 1,
  SWAT4_SPAWN_INANIMATE = 2
};

struct swat4_archetype_def {
  char name[64];
  char mesh[64];
  char primary_weapon[64];
  char backup_weapon[64];
  char voice_type[32];
  float morale_min, morale_max;
  float aggressive_chance;
  uint8_t is_female;
};

struct swat4_roster_entry {
  char archetype[64];
  int32_t chance;
};

struct swat4_roster_group {
  enum swat4_spawner_kind kind;
  char group_name[64];
  int32_t count_min, count_max;
  struct swat4_roster_entry entries[12];
  size_t nentries;
};

struct swat4_spawner_point {
  enum swat4_spawner_kind kind;
  char group_name[64];
  struct swat3_vec3 pos; /* floor-snapped SWAT3 world inches */
  float yaw_rad;
};

struct swat4_s4m_entrypoint {
  uint8_t is_officer;
  char label[48];
  char room_name[48];
  struct swat3_vec3 pos; /* floor-snapped SWAT3 world inches */
  float yaw_rad;
};

enum swat4_door_mat {
  SWAT4_DMAT_WOOD = 0,
  SWAT4_DMAT_GLASS,
  SWAT4_DMAT_METAL,
  SWAT4_DMAT_STEEL
};

struct swat4_s4m_door {
  char name[48];
  char left_room[48], right_room[48];
  struct swat3_vec3 hinge, latch;
  uint8_t is_locked, initially_open, is_mission_exit, is_double;
  uint8_t material; /* enum swat4_door_mat */
};

struct swat4_s4m_mission {
  char map_name[48];
  char title[96];
  struct swat3_scn scn;
  struct swat4_s4m_entrypoint entrypoints[16];
  size_t nentrypoints;
  struct swat4_s4m_door doors[160];
  size_t ndoors;
  struct swat4_spawner_point *spawners;
  size_t nspawners;
  struct swat4_roster_group *rosters;
  size_t nrosters;
  struct swat4_archetype_def *archetypes;
  size_t narchetypes;
  struct swat4_objective_spec objectives[16];
  size_t nobjectives;
};

int swat4_s4m_load_mission(const char *install_root,
                           const struct swat4_mission_info *info,
                           int include_static_meshes,
                           struct swat4_s4m_mission *out);
void swat4_s4m_free_mission(struct swat4_s4m_mission *m);

#endif
