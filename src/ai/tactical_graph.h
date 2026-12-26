/* SPDX-License-Identifier: GPL-3.0-or-later */

#ifndef SWAT3_AI_TACTICAL_GRAPH_H
#define SWAT3_AI_TACTICAL_GRAPH_H

#include <stddef.h>
#include <stdint.h>

#include "fmt/fmt.h"
#include "sa/sa.h"

struct swat3_sim;

#define SWAT3_TAC_MAX_NODES 512
#define SWAT3_TAC_MAX_GROUPS 64
#define SWAT3_TAC_MAX_NPCS 64

#define SWAT3_TAC_NODE_COVER (1u << 0)
#define SWAT3_TAC_NODE_ESCAPE (1u << 1)
#define SWAT3_TAC_NODE_STOP (1u << 2)
#define SWAT3_TAC_NODE_THREAT (1u << 3)
#define SWAT3_TAC_NODE_PATROL (1u << 4)
#define SWAT3_TAC_NODE_HAS_NEXT (1u << 5)

enum swat4_suspect_archetype {
    SWAT4_ARCH_STANDARD = 0,
    SWAT4_ARCH_VIP_BOSS = 1,
    SWAT4_ARCH_OBJECTIVE_GUARD = 2,
    SWAT4_ARCH_FLANKER = 3,
    SWAT4_ARCH_PATROLLER = 4
};

struct swat3_tac_node {
    struct swat3_vec3 pos;
    float stop_radius;
    uint32_t flags;
    int cell;
    char name[48];
};

struct swat3_tac_group {
    char name[48];
    struct swat3_vec3 origin;
    int member_count;
    uint8_t members[16];
};

struct swat3_npc_tac_state {
    uint8_t archetype;
    int8_t group_idx;
    uint8_t alt_route;
    uint8_t alt_route_ticks;
    int16_t alt_door_idx;
    struct swat3_vec3 alt_goal;
    int16_t patrol_node;
    uint8_t patrol_pause_ticks;
    float aggressive_chance;
    uint8_t is_boss;
};

struct swat3_tactical_graph {
    size_t nnodes, ngroups;
    uint8_t patrol_pairs_ready;
    uint8_t has_patrol_pairs;
    struct swat3_tac_node nodes[SWAT3_TAC_MAX_NODES];
    struct swat3_tac_group groups[SWAT3_TAC_MAX_GROUPS];
    struct swat3_npc_tac_state npc[SWAT3_TAC_MAX_NPCS];
};

struct swat3_npc_tac_snap {
    int16_t patrol_node;
    int16_t alt_door_idx;
    int8_t group_idx;
    uint8_t alt_route;
    uint8_t alt_route_ticks;
    uint8_t pad;
    struct swat3_vec3 alt_goal;
};

struct swat3_tac_snap {
    uint8_t valid;
    uint8_t pad[7];
    struct swat3_npc_tac_snap npc[SWAT3_TAC_MAX_NPCS];
};

void swat3_tactical_graph_reset(struct swat3_tactical_graph *tg);
void swat3_tactical_graph_prewarm(struct swat3_tactical_graph *tg, const struct swat3_sim *sim);
void swat3_tactical_graph_collect(struct swat3_tactical_graph *tg,
                                 const struct swat3_scn *scn,
                                 const struct swat3_sa_world *sa);
void swat3_tactical_graph_assign_npcs(struct swat3_tactical_graph *tg,
                                     const struct swat3_sim *sim);
int swat3_tactical_graph_find_cover(const struct swat3_tactical_graph *tg,
                                   const struct swat3_sim *sim,
                                   struct swat3_vec3 from, struct swat3_vec3 threat_eye,
                                   float max_dist, struct swat3_vec3 *out_pos);
int swat3_tactical_graph_find_escape(const struct swat3_tactical_graph *tg,
                                    const struct swat3_sim *sim,
                                    struct swat3_vec3 from, struct swat3_vec3 threat_pos,
                                    float max_dist, struct swat3_vec3 *out_pos);
int swat3_tactical_graph_find_threat_post(const struct swat3_tactical_graph *tg,
                                         const struct swat3_sim *sim,
                                         struct swat3_vec3 from, float max_dist,
                                         struct swat3_vec3 *out_pos);
int swat3_tactical_graph_next_patrol(struct swat3_tactical_graph *tg,
                                    const struct swat3_sim *sim, size_t npc_idx,
                                    struct swat3_vec3 from, struct swat3_vec3 *out_pos);
int swat3_tactical_graph_advance_patrol(struct swat3_tactical_graph *tg,
                                       const struct swat3_sim *sim, size_t npc_idx,
                                       struct swat3_vec3 from, struct swat3_vec3 *out_pos);
void swat3_tactical_graph_export_snap(const struct swat3_tactical_graph *tg,
                                    struct swat3_tac_snap *out);
void swat3_tactical_graph_import_snap(struct swat3_tactical_graph *tg,
                                    const struct swat3_sim *sim,
                                    const struct swat3_tac_snap *snap);
int swat3_tactical_graph_select_alt_portal(struct swat3_tactical_graph *tg,
                                   const struct swat3_sim *sim,
                                   size_t npc_idx, size_t peer_npc_idx,
                                   struct swat3_vec3 focus_pos,
                                   struct swat3_vec3 *out_goal, int *out_door_idx);
int swat3_tactical_graph_same_group(const struct swat3_tactical_graph *tg,
                                   size_t a, size_t b);

#endif
