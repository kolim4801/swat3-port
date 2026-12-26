/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "ai/tactical_graph.h"
#include "sim/sim.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PATROL_FLAGS (SWAT3_TAC_NODE_PATROL | SWAT3_TAC_NODE_STOP)

static unsigned char ascii_lower(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + ('a' - 'A')) : c;
}

static int ascii_prefix(const char *text, const char *prefix)
{
    while (*prefix) {
        if (ascii_lower((unsigned char)*text++) !=
            ascii_lower((unsigned char)*prefix++))
            return 0;
    }
    return 1;
}

static int ascii_equal(const char *text, const char *word)
{
    return ascii_prefix(text, word) && text[strlen(word)] == '\0';
}

static int contains_token(const char *text, const char *word)
{
    const size_t wlen = strlen(word);
    if (!text || wlen == 0u)
        return 0;

    for (const char *p = text; *p; ++p) {
        if (p != text && isalpha((unsigned char)p[-1]) &&
            !(isupper((unsigned char)p[0]) &&
              (islower((unsigned char)p[-1]) ||
               (isupper((unsigned char)p[-1]) && islower((unsigned char)p[1])))))
            continue;
        if (!ascii_prefix(p, word))
            continue;
        if (p[wlen] == '\0' || !isalpha((unsigned char)p[wlen]) ||
            (isupper((unsigned char)p[wlen]) &&
             (islower((unsigned char)p[wlen - 1]) ||
              (isupper((unsigned char)p[wlen - 1]) && islower((unsigned char)p[wlen + 1])))))
            return 1;
    }
    return 0;
}

static float dist_xz(struct swat3_vec3 a, struct swat3_vec3 b)
{
    return hypotf(a.x - b.x, a.z - b.z);
}

#define TAC_CANDIDATE_CAP 128u
struct tac_candidate {
    size_t index;
    float distance;
};

static int candidate_after(struct tac_candidate a, struct tac_candidate b, int descending)
{
    /* Equal distances retain the original graph traversal order. */
    if (a.distance == b.distance)
        return a.index > b.index;
    return descending ? a.distance < b.distance : a.distance > b.distance;
}

static void sift_candidates(struct tac_candidate *candidates, size_t root, size_t count,
                            int descending)
{
    const struct tac_candidate item = candidates[root];
    while (root < count / 2) {
        size_t child = 2 * root + 1;
        if (child + 1 < count && candidate_after(candidates[child + 1], candidates[child], descending))
            ++child;
        if (!candidate_after(candidates[child], item, descending))
            break;
        candidates[root] = candidates[child];
        root = child;
    }
    candidates[root] = item;
}

static void sort_candidates(struct tac_candidate *candidates, size_t count, int descending)
{
    for (size_t i = count / 2; i > 0; --i)
        sift_candidates(candidates, i - 1, count, descending);
    while (count > 1) {
        const struct tac_candidate last = candidates[--count];
        candidates[count] = candidates[0];
        candidates[0] = last;
        sift_candidates(candidates, 0, count, descending);
    }
}

static int parse_origin(const char *text, struct swat3_vec3 *pos)
{
    float *const axes[] = {&pos->x, &pos->y, &pos->z};
    if (!text)
        return 0;

    for (size_t i = 0; i < sizeof(axes) / sizeof(axes[0]); ++i) {
        char *end;
        *axes[i] = strtof(text, &end);
        if (end == text || !isfinite(*axes[i]))
            return 0;
        if (i < 2u && !isspace((unsigned char)*end))
            return 0;
        text = end;
    }
    while (isspace((unsigned char)*text))
        ++text;
    return *text == '\0';
}

static void copy_name(char *dest, size_t capacity, const char *name)
{
    size_t length = name ? strlen(name) : 0;
    if (length >= capacity)
        length = capacity - 1;
    if (length)
        memcpy(dest, name, length);
    dest[length] = '\0';
}

static int entity_flag(const struct swat3_scn_entity *entity, const char *key)
{
    const char *value = swat3_scn_ent_get(entity, key);
    if (!value)
        return 0;
    errno = 0;
    char *end = NULL;
    long v = strtol(value, &end, 10);
    while (isspace((unsigned char)*end))
        ++end;
    return errno == 0 && end != value && *end == '\0' && v != 0;
}

void swat3_tactical_graph_reset(struct swat3_tactical_graph *tg)
{
    if (!tg)
        return;
    memset(tg, 0, sizeof(*tg));
    for (size_t i = 0; i < SWAT3_TAC_MAX_NPCS; ++i) {
        tg->npc[i].group_idx = -1;
        tg->npc[i].alt_door_idx = -1;
        tg->npc[i].patrol_node = -1;
    }
}

void swat3_tactical_graph_collect(struct swat3_tactical_graph *tg,
                                 const struct swat3_scn *scn,
                                 const struct swat3_sa_world *sa)
{
    if (!tg || !scn)
        return;
    swat3_tactical_graph_reset(tg);
    for (size_t i = 0; i < scn->nentities; ++i) {
        const struct swat3_scn_entity *entity = &scn->entities[i];
        const char *classname = swat3_scn_ent_get(entity, "classname");
        struct swat3_vec3 pos;
        if (!classname || !parse_origin(swat3_scn_ent_get(entity, "origin"), &pos))
            continue;

        const char *name = swat3_scn_ent_get(entity, "TargetName");
        if (!name || !*name)
            name = swat3_scn_ent_get(entity, "targetname");

        if (ascii_equal(classname, "info_commandgroup")) {
            if (tg->ngroups < SWAT3_TAC_MAX_GROUPS) {
                struct swat3_tac_group *group = &tg->groups[tg->ngroups++];
                group->origin = pos;
                copy_name(group->name, sizeof(group->name), name);
            }
            continue;
        }
        if (tg->nnodes == SWAT3_TAC_MAX_NODES)
            continue;

        uint32_t flags = 0;
        float stop_radius = 48.0f;
        if (ascii_equal(classname, "waypointnode")) {
            if (entity_flag(entity, "CoverNode"))
                flags |= SWAT3_TAC_NODE_COVER;
            if (entity_flag(entity, "EscapeNode"))
                flags |= SWAT3_TAC_NODE_ESCAPE;
            if (entity_flag(entity, "StopNode"))
                flags |= SWAT3_TAC_NODE_STOP;
            if (!flags)
                flags = SWAT3_TAC_NODE_PATROL;

            const char *radius = swat3_scn_ent_get(entity, "StopNodeRadius");
            if (radius) {
                char *end;
                const float value = strtof(radius, &end);
                if (end != radius && isfinite(value)) {
                    while (isspace((unsigned char)*end))
                        ++end;
                    if (*end == '\0')
                        stop_radius = value;
                }
            }
        } else if (ascii_equal(classname, "threatnode")) {
            flags = SWAT3_TAC_NODE_THREAT | SWAT3_TAC_NODE_COVER;
        } else if (ascii_equal(classname, "PatrolPoint") ||
                   ascii_equal(classname, "PathNode") ||
                   ascii_equal(classname, "NavigationPoint")) {
            flags = SWAT3_TAC_NODE_PATROL;
        } else if (ascii_equal(classname, "CoverNode")) {
            flags = SWAT3_TAC_NODE_COVER;
        } else if (ascii_equal(classname, "EscapeNode")) {
            flags = SWAT3_TAC_NODE_ESCAPE;
        } else {
            continue;
        }

        struct swat3_tac_node *node = &tg->nodes[tg->nnodes++];
        node->pos = pos;
        node->flags = flags;
        node->stop_radius = stop_radius;
        node->cell = sa ? swat3_sa_cell_at(sa, pos) : -1;
        copy_name(node->name, sizeof(node->name), name);
    }
}

static void classify(struct swat3_npc_tac_state *state,
                     const char *name, const char *char_id)
{
    static const struct {
        enum swat4_suspect_archetype archetype;
        float aggressive_chance;
        const char *words[13];
    } profiles[] = {
        {SWAT4_ARCH_VIP_BOSS, 0.75f,
         {"boss", "vip", "leader", "fairfax", "taronne", "lawrence", "stetchkov",
          "lian", "keller", "hadeon", "chief", "commander", NULL}},
        {SWAT4_ARCH_OBJECTIVE_GUARD, 0.65f,
         {"bomb", "guard", "sentry", "defend", "vault", "lab", "security", "static"}},
        {SWAT4_ARCH_FLANKER, 0.70f,
         {"flank", "roam", "assault", "raider", "gunman", "enforcer", "hitman", "hunter"}},
        {SWAT4_ARCH_PATROLLER, 0.45f, {"patrol", "scout", "lookout"}}
    };
    for (size_t i = 0; i < sizeof(profiles) / sizeof(profiles[0]); ++i) {
        for (size_t j = 0; profiles[i].words[j]; ++j) {
            const char *word = profiles[i].words[j];
            if (contains_token(name, word) || contains_token(char_id, word)) {
                state->archetype = profiles[i].archetype;
                state->aggressive_chance = profiles[i].aggressive_chance;
                state->is_boss = state->archetype == SWAT4_ARCH_VIP_BOSS;
                return;
            }
        }
    }
}

static void ensure_patrol_pairs(struct swat3_tactical_graph *tg, const struct swat3_sim *sim);

void swat3_tactical_graph_assign_npcs(struct swat3_tactical_graph *tg,
                                     const struct swat3_sim *sim)
{
    if (!tg || !sim)
        return;

    if (!tg->patrol_pairs_ready)
        ensure_patrol_pairs(tg, sim);

    for (size_t i = 0; i < tg->ngroups; ++i)
        tg->groups[i].member_count = 0;

    for (size_t i = 0; i < SWAT3_TAC_MAX_NPCS; ++i) {
        struct swat3_npc_tac_state *state = &tg->npc[i];
        state->group_idx = -1;
        state->patrol_node = -1;
        state->alt_route = 0u;
        state->alt_route_ticks = 0u;
        state->alt_door_idx = -1;
        state->alt_goal = (struct swat3_vec3){0};
        state->archetype = SWAT4_ARCH_STANDARD;
        state->aggressive_chance = 0.50f;
        state->is_boss = 0;
        if (i >= sim->nnpcs || !sim->npcs[i].active ||
            sim->npcs[i].role != SWAT3_ROLE_SUSPECT || sim->npcs[i].friendly)
            continue;

        classify(state, sim->npcs[i].name, sim->npcs[i].char_id);
        const struct swat3_vec3 pos = sim->npcs[i].pos;
        float best_dist = 600.0f;
        for (size_t g = 0; g < tg->ngroups; ++g) {
            if (tg->groups[g].member_count >= 16 ||
                !(fabsf(tg->groups[g].origin.y - pos.y) <= 48.0f))
                continue;
            const float distance = dist_xz(pos, tg->groups[g].origin);
            if (distance <= best_dist && (state->group_idx < 0 || distance < best_dist)) {
                state->group_idx = (int8_t)g;
                best_dist = distance;
            }
        }
        if (state->group_idx >= 0) {
            struct swat3_tac_group *group = &tg->groups[state->group_idx];
            group->members[group->member_count++] = (uint8_t)i;
        }
    }
}

static int patrol_step_clear(const struct swat3_sim *sim, struct swat3_vec3 from,
                             struct swat3_vec3 to)
{
    const float init_d = dist_xz(from, to);
    if (!isfinite(init_d) || init_d > 16384.0f)
        return 0;
    const unsigned max_steps = (unsigned)ceilf(init_d / 16.0f) + 4u;
    if (swat3_sim_segment_blocked_by_wall(sim, from, to))
        return 0;
    struct swat3_vec3 probe = from;
    float rem = init_d;
    for (unsigned s = 0; s < max_steps; ++s) {
        if (!(rem > 1e-3f))
            break;
        const float dx = to.x - probe.x;
        const float dz = to.z - probe.z;
        const float step = fminf(16.0f, rem);
        if (!swat3_sim_walk_ai(sim, &probe, dx / rem * step, dz / rem * step, 36.0f))
            return 0;
        rem = dist_xz(probe, to);
    }
    return dist_xz(probe, to) <= 0.1f && fabsf(probe.y - to.y) <= 16.0f;
}

int swat3_tactical_graph_find_cover(const struct swat3_tactical_graph *tg,
                                   const struct swat3_sim *sim,
                                   struct swat3_vec3 from, struct swat3_vec3 threat_eye,
                                   float max_dist, struct swat3_vec3 *out_pos)
{
    if (!tg || !sim || !out_pos)
        return 0;
    if (!isfinite(max_dist) || max_dist < 0.0f)
        return 0;
    const struct swat3_vec3 from_eye = {from.x, from.y + 44.0f, from.z};
    int found = 0;
    for (size_t i = 0; i < tg->nnodes; ++i) {
        const struct swat3_tac_node *node = &tg->nodes[i];
        if (!(node->flags & SWAT3_TAC_NODE_COVER) || !(fabsf(node->pos.y - from.y) <= 48.0f))
            continue;
        const float distance = dist_xz(from, node->pos);
        if (!(distance <= max_dist) || (found && distance == max_dist))
            continue;

        const struct swat3_vec3 eye = {node->pos.x, node->pos.y + 44.0f, node->pos.z};
        const struct swat3_vec3 crouch_eye = {node->pos.x, node->pos.y + 36.0f, node->pos.z};
        if (swat3_sa_segment_clear(&sim->sa, &sim->scn, threat_eye, crouch_eye) ||
            !swat3_sa_segment_clear(&sim->sa, &sim->scn, from_eye, eye) ||
            !patrol_step_clear(sim, from, node->pos))
            continue;

        *out_pos = node->pos;
        max_dist = distance;
        found = 1;
    }
    return found;
}

int swat3_tactical_graph_find_escape(const struct swat3_tactical_graph *tg,
                                    const struct swat3_sim *sim,
                                    struct swat3_vec3 from, struct swat3_vec3 threat_pos,
                                    float max_dist, struct swat3_vec3 *out_pos)
{
    if (!tg || !sim || !out_pos)
        return 0;
    if (!isfinite(max_dist) || max_dist < 0.0f)
        return 0;
    const struct swat3_vec3 from_eye = {from.x, from.y + 44.0f, from.z};
    int found = 0;
    const float threat_dist = dist_xz(from, threat_pos);
    float best_dist = threat_dist + 8.0f;
    struct tac_candidate candidates[TAC_CANDIDATE_CAP];
    size_t count = 0;
    int overflow = 0;
    for (size_t i = 0; i < tg->nnodes; ++i) {
        const struct swat3_tac_node *node = &tg->nodes[i];
        const float node_from_dist = dist_xz(from, node->pos);
        if (!(node->flags & SWAT3_TAC_NODE_ESCAPE) || !(fabsf(node->pos.y - from.y) <= 48.0f) ||
            !(node_from_dist <= max_dist))
            continue;

        if (threat_dist > 1.0f && node_from_dist > 1.0f) {
            const float nx = (node->pos.x - from.x) / node_from_dist;
            const float nz = (node->pos.z - from.z) / node_from_dist;
            const float tx = (from.x - threat_pos.x) / threat_dist;
            const float tz = (from.z - threat_pos.z) / threat_dist;
            if (!(nx * tx + nz * tz > 0.25f))
                continue;
        }

        const float distance = dist_xz(node->pos, threat_pos);
        if (distance > best_dist) {
            if (!overflow && count < TAC_CANDIDATE_CAP) {
                candidates[count++] = (struct tac_candidate){i, distance};
                continue;
            }
            if (!overflow) {
                overflow = 1;
                i = (size_t)-1;
                continue;
            }
            const struct swat3_vec3 node_eye = {node->pos.x, node->pos.y + 44.0f, node->pos.z};
            if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, from_eye, node_eye) ||
                !patrol_step_clear(sim, from, node->pos))
                continue;
            *out_pos = node->pos;
            best_dist = distance;
            found = 1;
        }
    }
    if (!overflow) {
        sort_candidates(candidates, count, 1);
        for (size_t i = 0; i < count; ++i) {
            const struct swat3_tac_node *node = &tg->nodes[candidates[i].index];
            const struct swat3_vec3 node_eye = {node->pos.x, node->pos.y + 44.0f, node->pos.z};
            if (swat3_sa_segment_clear(&sim->sa, &sim->scn, from_eye, node_eye) &&
                patrol_step_clear(sim, from, node->pos)) {
                *out_pos = node->pos;
                return 1;
            }
        }
    }
    return found;
}

int swat3_tactical_graph_find_threat_post(const struct swat3_tactical_graph *tg,
                                         const struct swat3_sim *sim,
                                         struct swat3_vec3 from, float max_dist,
                                         struct swat3_vec3 *out_pos)
{
    if (!tg || !sim || !out_pos)
        return 0;
    if (!isfinite(max_dist) || max_dist < 0.0f)
        return 0;

    const struct swat3_vec3 from_eye = {from.x, from.y + 44.0f, from.z};
    int found = 0;
    for (size_t i = 0; i < tg->nnodes; ++i) {
        const struct swat3_tac_node *node = &tg->nodes[i];
        const struct swat3_vec3 pos = node->pos;
        if (!(node->flags & SWAT3_TAC_NODE_THREAT) || !(fabsf(node->pos.y - from.y) <= 48.0f))
            continue;
        const float distance = dist_xz(from, pos);
        if (!(distance <= max_dist) || (found && distance == max_dist))
            continue;

        const struct swat3_vec3 node_eye = {pos.x, pos.y + 44.0f, pos.z};
        if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, from_eye, node_eye) ||
            !patrol_step_clear(sim, from, node->pos))
            continue;

        *out_pos = pos;
        max_dist = distance;
        found = 1;
    }
    return found;
}

static int patrol_same_floor(const struct swat3_tac_node *node, struct swat3_vec3 from)
{
    return (node->flags & PATROL_FLAGS) && fabsf(node->pos.y - from.y) <= 48.0f;
}

static float patrol_arrive_radius(const struct swat3_tac_node *node)
{
    if ((node->flags & SWAT3_TAC_NODE_STOP) && node->stop_radius > 0.0f)
        return fminf(128.0f, fmaxf(16.0f, node->stop_radius));
    return 16.0f;
}

static int floor_segment_clear(const struct swat3_sim *sim, struct swat3_vec3 a,
                               struct swat3_vec3 b, float stride);

static int patrol_walls_clear(const struct swat3_sim *sim, struct swat3_vec3 from,
                              struct swat3_vec3 to)
{
    if (swat3_sim_segment_blocked_by_wall(sim, from, to))
        return 0;

    const float distance = dist_xz(from, to);
    if (distance > 1.0f) {
        const float dx = 12.0f * (-(to.z - from.z) / distance);
        const float dz = 12.0f * ((to.x - from.x) / distance);
        const struct swat3_vec3 from_left = {from.x + dx, from.y, from.z + dz};
        const struct swat3_vec3 to_left = {to.x + dx, to.y, to.z + dz};
        const struct swat3_vec3 from_right = {from.x - dx, from.y, from.z - dz};
        const struct swat3_vec3 to_right = {to.x - dx, to.y, to.z - dz};
        if (swat3_sim_segment_blocked_by_wall(sim, from_left, to_left) ||
            swat3_sim_segment_blocked_by_wall(sim, from_right, to_right))
            return 0;
    }

    return 1;
}

static int patrol_leg_clear(const struct swat3_sim *sim, struct swat3_vec3 from,
                            struct swat3_vec3 to)
{
    const struct swat3_vec3 from_eye = {from.x, from.y + 44.0f, from.z};
    const struct swat3_vec3 to_eye = {to.x, to.y + 44.0f, to.z};
    return patrol_walls_clear(sim, from, to) &&
           floor_segment_clear(sim, from, to, 4.0f) &&
           (sim->loaded == 1 || sim->scn.submodels ||
            swat3_sa_segment_clear(&sim->sa, &sim->scn, from_eye, to_eye));
}

static void ensure_patrol_pairs(struct swat3_tactical_graph *tg, const struct swat3_sim *sim)
{
    tg->has_patrol_pairs = 0u;
    for (size_t i = 0; i < tg->nnodes; ++i) {
        struct swat3_tac_node *node = &tg->nodes[i];
        node->flags &= ~SWAT3_TAC_NODE_HAS_NEXT;
        if (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys)) {
            float fy;
            if ((swat3_sim_find_floor_y(sim, node->pos.x, node->pos.y,
                                        node->pos.z, &fy) &&
                 fabsf(fy - node->pos.y) <= 72.0f) ||
                (swat3_sim_find_floor_y(sim, node->pos.x, node->pos.y + 33.0f,
                                        node->pos.z, &fy) &&
                 fabsf(fy - node->pos.y) <= 72.0f))
                node->pos.y = fy;
        }
    }

    for (size_t i = 0; i < tg->nnodes; ++i) {
        struct swat3_tac_node *node = &tg->nodes[i];
        if (!(node->flags & PATROL_FLAGS))
            continue;
        const float arrive_radius = patrol_arrive_radius(node);
        for (size_t j = i + 1u; j < tg->nnodes; ++j) {
            struct swat3_tac_node *next = &tg->nodes[j];
            if (fabsf(next->pos.x - node->pos.x) > 480.0f ||
                fabsf(next->pos.z - node->pos.z) > 480.0f)
                continue;
            if (((node->flags & SWAT3_TAC_NODE_HAS_NEXT) &&
                 (next->flags & SWAT3_TAC_NODE_HAS_NEXT)) ||
                !patrol_same_floor(next, node->pos))
                continue;
            const float distance = dist_xz(node->pos, next->pos);
            if (!(distance <= 480.0f && distance > arrive_radius + patrol_arrive_radius(next)))
                continue;

            if (!patrol_leg_clear(sim, node->pos, next->pos) ||
                !patrol_leg_clear(sim, next->pos, node->pos))
                continue;
            node->flags |= SWAT3_TAC_NODE_HAS_NEXT;
            next->flags |= SWAT3_TAC_NODE_HAS_NEXT;
            tg->has_patrol_pairs = 1u;
        }
    }
    tg->patrol_pairs_ready = 1u;
}

void swat3_tactical_graph_prewarm(struct swat3_tactical_graph *tg, const struct swat3_sim *sim)
{
    if (tg && sim && !tg->patrol_pairs_ready)
        ensure_patrol_pairs(tg, sim);
}

int swat3_tactical_graph_next_patrol(struct swat3_tactical_graph *tg,
                                    const struct swat3_sim *sim, size_t npc_idx,
                                    struct swat3_vec3 from, struct swat3_vec3 *out_pos)
{
    if (!tg || !sim || !out_pos || npc_idx >= SWAT3_TAC_MAX_NPCS)
        return 0;

    struct swat3_npc_tac_state *state = &tg->npc[npc_idx];
    if (!tg->patrol_pairs_ready)
        ensure_patrol_pairs(tg, sim);
    if (!tg->has_patrol_pairs) {
        state->patrol_node = -1;
        return 0;
    }

    const int current = state->patrol_node;
    if (current >= 0 && (size_t)current < tg->nnodes &&
        patrol_same_floor(&tg->nodes[current], from) &&
        dist_xz(from, tg->nodes[current].pos) <= 640.0f &&
        patrol_walls_clear(sim, from, tg->nodes[current].pos) &&
        (sim->loaded == 1 || sim->scn.submodels ||
         swat3_sa_segment_clear(&sim->sa, &sim->scn,
                                (struct swat3_vec3){from.x, from.y + 44.0f, from.z},
                                (struct swat3_vec3){tg->nodes[current].pos.x,
                                                    tg->nodes[current].pos.y + 44.0f,
                                                    tg->nodes[current].pos.z}))) {
        *out_pos = tg->nodes[current].pos;
        return 1;
    }

    size_t best = tg->nnodes;
    float best_dist = INFINITY;
    struct tac_candidate candidates[TAC_CANDIDATE_CAP];
    size_t count = 0;
    int overflow = 0;
    for (size_t i = 0; i < tg->nnodes; ++i) {
        const struct swat3_tac_node *node = &tg->nodes[i];
        if (!(node->flags & SWAT3_TAC_NODE_HAS_NEXT) || !patrol_same_floor(node, from))
            continue;
        const float distance = dist_xz(from, node->pos);
        if (!(distance <= 480.0f && distance > patrol_arrive_radius(node) &&
              distance < best_dist))
            continue;
        if (!overflow && count < TAC_CANDIDATE_CAP) {
            candidates[count++] = (struct tac_candidate){i, distance};
            continue;
        }
        if (!overflow) {
            overflow = 1;
            i = (size_t)-1;
            continue;
        }
        if (!patrol_leg_clear(sim, from, node->pos))
            continue;
        best_dist = distance;
        best = i;
    }
    if (!overflow) {
        sort_candidates(candidates, count, 0);
        for (size_t i = 0; i < count; ++i) {
            if (patrol_leg_clear(sim, from, tg->nodes[candidates[i].index].pos)) {
                best = candidates[i].index;
                break;
            }
        }
    }
    if (best < tg->nnodes) {
        state->patrol_node = (int16_t)best;
        *out_pos = tg->nodes[best].pos;
        return 1;
    }
    state->patrol_node = -1;
    return 0;
}

int swat3_tactical_graph_advance_patrol(struct swat3_tactical_graph *tg,
                                       const struct swat3_sim *sim, size_t npc_idx,
                                       struct swat3_vec3 from, struct swat3_vec3 *out_pos)
{
    if (!tg || !sim || npc_idx >= SWAT3_TAC_MAX_NPCS)
        return 0;

    if (!tg->patrol_pairs_ready)
        ensure_patrol_pairs(tg, sim);

    struct swat3_npc_tac_state *state = &tg->npc[npc_idx];
    const int current = state->patrol_node;
    const int valid_cur = current >= 0 && (size_t)current < tg->nnodes;
    if (tg->nnodes > 0u) {
        const size_t start = valid_cur ? ((size_t)current + 1u) % tg->nnodes : 0u;
        for (size_t offset = 0; offset < tg->nnodes; ++offset) {
            const size_t i = (start + offset) % tg->nnodes;
            const struct swat3_tac_node *node = &tg->nodes[i];
            if (i == (size_t)current ||
                !(node->flags & SWAT3_TAC_NODE_HAS_NEXT) ||
                !patrol_same_floor(node, from))
                continue;
            float max_distance = 480.0f;
            if (valid_cur && fabsf(tg->nodes[current].pos.y - node->pos.y) <= 48.0f) {
                const float cur_r = patrol_arrive_radius(&tg->nodes[current]);
                const float pair_dist = dist_xz(tg->nodes[current].pos, node->pos);
                if (!(pair_dist <= 480.0f && pair_dist > cur_r + patrol_arrive_radius(node)))
                    continue;
                max_distance += cur_r;
            }
            const float distance = dist_xz(from, node->pos);
            if (!(distance <= max_distance && distance > patrol_arrive_radius(node)) ||
                !patrol_leg_clear(sim, from, node->pos) ||
                !patrol_leg_clear(sim, node->pos, from))
                continue;
            state->patrol_node = (int16_t)i;
            if (out_pos)
                *out_pos = node->pos;
            return 1;
        }
    }

    state->patrol_node = -1;
    return 0;
}

static struct swat3_vec3 portal_crossing_pos(const struct swat3_sim *sim,
                                             struct swat3_vec3 pos, int door)
{
    if (door >= 0) {
        const struct swat3_vec3 hinge = sim->doors[door].hinge;
        const struct swat3_vec3 latch = sim->doors[door].latch;
        return (struct swat3_vec3){
            0.5f * (hinge.x + latch.x),
            0.5f * (hinge.y + latch.y),
            0.5f * (hinge.z + latch.z),
        };
    }
    if (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys)) {
        float fy = pos.y;
        if (swat3_sim_find_floor_y(sim, pos.x, pos.y, pos.z, &fy) &&
            fabsf(fy - pos.y) <= 72.0f)
            pos.y = fy;
    }
    return pos;
}

static struct swat3_vec3 portal_approach_eye(struct swat3_vec3 npc_pos,
                                            struct swat3_vec3 pos, float npc_dist,
                                            int closed_panel)
{
    if (closed_panel && npc_dist > 4.0f) {
        pos.x += 3.0f * ((npc_pos.x - pos.x) / npc_dist);
        pos.z += 3.0f * ((npc_pos.z - pos.z) / npc_dist);
    }
    pos.y += 44.0f;
    return pos;
}

static int portal_cross_goal(const struct swat3_sim *sim, struct swat3_vec3 npc_pos,
                             struct swat3_vec3 pos, float npc_dist, int door_idx,
                             struct swat3_vec3 focus_pos, float focus_dist,
                             struct swat3_vec3 *out_goal)
{
    const int has_door = door_idx >= 0 && (size_t)door_idx < sim->ndoors;
    float lx = 0.0f;
    float lz = 0.0f;
    float llen = 0.0f;
    if (has_door && !(sim->doors[door_idx].door_flags & SWAT3_DOOR_SLIDING)) {
        const struct swat3_vec3 hinge = sim->doors[door_idx].hinge;
        const struct swat3_vec3 latch = sim->doors[door_idx].latch;
        lx = latch.x - hinge.x;
        lz = latch.z - hinge.z;
        llen = hypotf(lx, lz);
    }
    float cx;
    float cz;
    if (llen > 1.0f) {
        cx = -lz / llen;
        cz = lx / llen;
        const float side = (pos.x - npc_pos.x) * cx + (pos.z - npc_pos.z) * cz;
        if (fabsf(side) < 1e-4f) {
            if ((focus_pos.x - pos.x) * cx + (focus_pos.z - pos.z) * cz < 0.0f) {
                cx = -cx;
                cz = -cz;
            }
        } else if (side < 0.0f) {
            cx = -cx;
            cz = -cz;
        }
    } else if (npc_dist > 1.0f) {
        cx = (pos.x - npc_pos.x) / npc_dist;
        cz = (pos.z - npc_pos.z) / npc_dist;
    } else {
        cx = (focus_pos.x - pos.x) / focus_dist;
        cz = (focus_pos.z - pos.z) / focus_dist;
    }

    struct swat3_vec3 goal = {pos.x + 24.0f * cx, pos.y, pos.z + 24.0f * cz};
    if (sim->loaded == 1 && (sim->floor_surfaces || sim->scn.polys)) {
        float fy;
        if (swat3_sim_find_floor_y(sim, goal.x, goal.y, goal.z, &fy) &&
            fy <= goal.y + 15.0f && fy >= goal.y - 36.0f)
            goal.y = fy;
    }
    if (!(dist_xz(goal, focus_pos) < focus_dist))
        return 0;

    const float start_off = (has_door && sim->scn.submodels != NULL &&
                             fabsf(sim->doors[door_idx].open_deg) < 10.0f) ? 3.0f : 0.0f;
    const struct swat3_vec3 door_eye = {
        pos.x + start_off * cx, pos.y + 44.0f, pos.z + start_off * cz,
    };
    const struct swat3_vec3 goal_eye = {goal.x, goal.y + 44.0f, goal.z};
    if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, door_eye, goal_eye))
        return 0;

    *out_goal = goal;
    return 1;
}

struct portal_candidate {
    float score;
    int door;
    int portal_idx;
    struct swat3_vec3 goal;
};

static int floor_segment_clear(const struct swat3_sim *sim, struct swat3_vec3 a,
                               struct swat3_vec3 b, float stride)
{
    if (sim->loaded != 1 || (!sim->floor_surfaces && !sim->scn.polys))
        return 1;

    const float dist = dist_xz(a, b);
    if (!isfinite(dist))
        return 0;

    const int steps = (int)fmaxf(1.0f, ceilf(dist / stride));
    float prev_y = a.y;
    for (int i = 0; i <= steps; ++i) {
        const float t = (float)i / (float)steps;
        const float x = (1.0f - t) * a.x + t * b.x;
        const float z = (1.0f - t) * a.z + t * b.z;
        float fy;
        if (!swat3_sim_find_floor_y(sim, x, prev_y, z, &fy) ||
            !(fy <= prev_y + 15.0f && fy >= prev_y - 36.0f))
            return 0;
        prev_y = fy;
    }
    return b.y <= prev_y + 15.0f && b.y >= prev_y - 36.0f;
}

static void score_portal_candidate(const struct swat3_sim *sim,
                                   const struct swat3_npc_tac_state *state,
                                   struct swat3_vec3 npc_pos, struct swat3_vec3 focus_pos,
                                   struct swat3_vec3 ref_pos, int have_peer,
                                   float ref_x, float ref_z, struct swat3_vec3 pos,
                                   int door, int portal_idx, struct portal_candidate *best)
{
    if (door >= 0) {
        if (door == state->alt_door_idx ||
            (size_t)door >= sim->ndoors || (size_t)door >= SWAT3_MAX_DOORS ||
            door > INT16_MAX ||
            (sim->doors[door].door_flags & (SWAT3_DOOR_DELETED | SWAT3_DOOR_WEDGED)) ||
            sim->doors[door].locked ||
            (swat3_door_is_trigger_only(&sim->doors[door]) &&
             fabsf(sim->doors[door].open_deg) < 10.0f))
            return;

    } else if (portal_idx < 0 || state->alt_door_idx == -(portal_idx + 2)) {
        return;
    }
    pos = portal_crossing_pos(sim, pos, door);
    if (fabsf(pos.y - npc_pos.y) > 48.0f)
        return;

    const float npc_dist = dist_xz(npc_pos, pos);
    const float focus_dist = dist_xz(focus_pos, pos);
    if (npc_dist > 560.0f || focus_dist < 40.0f || focus_dist > 640.0f ||
        (have_peer && dist_xz(ref_pos, pos) < 64.0f))
        return;

    const float dot = (ref_x * (pos.x - focus_pos.x) +
                       ref_z * (pos.z - focus_pos.z)) / focus_dist;
    if (dot >= 0.55f)
        return;

    const struct swat3_vec3 npc_eye = {npc_pos.x, npc_pos.y + 44.0f, npc_pos.z};
    const int closed_door = door >= 0 && fabsf(sim->doors[door].open_deg) < 10.0f;
    const int closed_panel = closed_door && sim->scn.submodels != NULL;
    const struct swat3_vec3 approach_eye = portal_approach_eye(npc_pos, pos, npc_dist,
                                                              closed_panel);
    if (!swat3_sa_segment_clear(&sim->sa, &sim->scn, npc_eye, approach_eye))
        return;

    struct swat3_vec3 goal;
    if (swat3_sim_segment_blocked_by_wall(sim, npc_pos, pos) ||
        !portal_cross_goal(sim, npc_pos, pos, npc_dist, door, focus_pos, focus_dist, &goal) ||
        !(fabsf(goal.y - focus_pos.y) <= 48.0f && dist_xz(goal, focus_pos) <= 640.0f) ||
        swat3_sim_segment_blocked_by_wall(sim, pos, goal) ||
        !(dist_xz(npc_pos, goal) <= 600.0f))
        return;
    if (closed_door) {
        struct swat3_vec3 approach_pos = npc_pos;
        if (npc_dist > 44.0f) {
            approach_pos = pos;
            approach_pos.x += 40.0f * ((npc_pos.x - pos.x) / npc_dist);
            approach_pos.z += 40.0f * ((npc_pos.z - pos.z) / npc_dist);
            if (!patrol_step_clear(sim, npc_pos, approach_pos))
                return;
        }
        const struct swat3_vec3 far_start = {
            pos.x + 0.75f * (goal.x - pos.x),
            pos.y,
            pos.z + 0.75f * (goal.z - pos.z),
        };
        if (!floor_segment_clear(sim, approach_pos, pos, 4.0f) ||
            !floor_segment_clear(sim, pos, far_start, 4.0f) ||
            !patrol_step_clear(sim, far_start, goal))
            return;
    } else if ((door >= 0 && !(fabsf(sim->doors[door].open_deg) >= 10.0f)) ||
               !patrol_step_clear(sim, npc_pos, pos) ||
               !patrol_step_clear(sim, pos, goal)) {
        return;
    }

    const float score = npc_dist + 0.5f * focus_dist + 220.0f * dot;
    if (score < best->score)
        *best = (struct portal_candidate){score, door, portal_idx, goal};
}

int swat3_tactical_graph_select_alt_portal(struct swat3_tactical_graph *tg,
                                          const struct swat3_sim *sim,
                                          size_t npc_idx, size_t peer_npc_idx,
                                          struct swat3_vec3 focus_pos,
                                          struct swat3_vec3 *out_goal, int *out_door_idx)
{
    if (!tg || !sim || !out_goal || npc_idx >= SWAT3_TAC_MAX_NPCS || npc_idx >= sim->nnpcs)
        return 0;

    struct swat3_npc_tac_state *state = &tg->npc[npc_idx];
    const struct swat3_vec3 npc_pos = sim->npcs[npc_idx].pos;
    if (!(fabsf(focus_pos.y - npc_pos.y) <= 48.0f))
        return 0;

    const int have_peer = peer_npc_idx < sim->nnpcs && peer_npc_idx != npc_idx &&
                          sim->npcs[peer_npc_idx].active;
    const struct swat3_vec3 ref_pos = have_peer ? sim->npcs[peer_npc_idx].pos : npc_pos;
    const float ref_dist = dist_xz(ref_pos, focus_pos);
    if (!(ref_dist > 1.0f))
        return 0;
    const float ref_x = (ref_pos.x - focus_pos.x) / ref_dist;
    const float ref_z = (ref_pos.z - focus_pos.z) / ref_dist;

    struct portal_candidate best = {.score = INFINITY, .door = -1};
    uint8_t door_seen[SWAT3_MAX_DOORS] = {0};
    for (int i = 0; i < sim->sa.nportals && i < SWAT3_SA_MAX_PORTALS; ++i) {
        const int door = sim->sa.portals[i].door_idx;
        if (door >= 0 && (size_t)door < SWAT3_MAX_DOORS)
            door_seen[door] = 1u;
        if (door < 0 && !(sim->sa.portals[i].open_fraction > 0.0f))
            continue;
        score_portal_candidate(sim, state, npc_pos, focus_pos, ref_pos, have_peer,
                               ref_x, ref_z, sim->sa.portals[i].pos, door, i, &best);
    }

    for (size_t d = 0; d < sim->ndoors && d < SWAT3_MAX_DOORS; ++d) {
        if (door_seen[d])
            continue;
        score_portal_candidate(sim, state, npc_pos, focus_pos, ref_pos, have_peer,
                               ref_x, ref_z, (struct swat3_vec3){0}, (int)d, -1, &best);
    }

    if (!isfinite(best.score))
        return 0;

    state->alt_route = 1;
    state->alt_route_ticks = 240u;
    state->alt_door_idx = best.door < 0 ? (int16_t)(-(best.portal_idx + 2)) : (int16_t)best.door;
    state->alt_goal = best.goal;
    *out_goal = best.goal;
    if (out_door_idx)
        *out_door_idx = best.door < 0 ? -1 : best.door;
    return 1;
}

void swat3_tactical_graph_export_snap(const struct swat3_tactical_graph *tg,
                                    struct swat3_tac_snap *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    if (!tg)
        return;

    out->valid = 1u;
    for (size_t i = 0; i < SWAT3_TAC_MAX_NPCS; ++i) {
        const struct swat3_npc_tac_state *state = &tg->npc[i];
        struct swat3_npc_tac_snap *npc = &out->npc[i];
        npc->patrol_node = state->patrol_node;
        npc->alt_door_idx = state->alt_door_idx;
        npc->group_idx = state->group_idx;
        npc->alt_route = state->alt_route;
        npc->alt_route_ticks = state->alt_route_ticks;
        npc->alt_goal = state->alt_goal;
    }
}

void swat3_tactical_graph_import_snap(struct swat3_tactical_graph *tg,
                                    const struct swat3_sim *sim,
                                    const struct swat3_tac_snap *snap)
{
    if (!tg || !sim)
        return;
    if (!tg->patrol_pairs_ready)
        swat3_tactical_graph_collect(tg, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(tg, sim);
    if (!snap || !snap->valid)
        return;

    for (size_t g = 0; g < SWAT3_TAC_MAX_GROUPS; ++g)
        tg->groups[g].member_count = 0;

    for (size_t i = 0; i < SWAT3_TAC_MAX_NPCS; ++i) {
        /* Assignment already reset the tactical fields for these slots. */
        if (i >= sim->nnpcs || !sim->npcs[i].active ||
            sim->npcs[i].role != SWAT3_ROLE_SUSPECT || sim->npcs[i].friendly)
            continue;

        struct swat3_npc_tac_state *state = &tg->npc[i];
        const struct swat3_npc_tac_snap *npc = &snap->npc[i];
        const int8_t group_idx = npc->group_idx;
        state->group_idx = -1;
        if (group_idx >= 0 && (size_t)group_idx < tg->ngroups &&
            (size_t)group_idx < SWAT3_TAC_MAX_GROUPS &&
            tg->groups[group_idx].member_count < 16) {
            struct swat3_tac_group *group = &tg->groups[group_idx];
            state->group_idx = group_idx;
            group->members[group->member_count++] = (uint8_t)i;
        }

        const int16_t patrol_node = npc->patrol_node;
        state->patrol_node = patrol_node >= 0 && (size_t)patrol_node < tg->nnodes &&
                             (size_t)patrol_node < SWAT3_TAC_MAX_NODES &&
                             (tg->nodes[patrol_node].flags & SWAT3_TAC_NODE_HAS_NEXT)
                                 ? patrol_node : -1;

        const int16_t door_idx = npc->alt_door_idx;
        const int portal_idx = -(int)door_idx - 2;
        state->alt_door_idx =
            ((door_idx >= 0 && (size_t)door_idx < sim->ndoors &&
              (size_t)door_idx < SWAT3_MAX_DOORS) ||
             (door_idx <= -2 && portal_idx < sim->sa.nportals &&
              portal_idx < SWAT3_SA_MAX_PORTALS &&
              sim->sa.portals[portal_idx].door_idx < 0)) ? door_idx : -1;
        state->alt_route_ticks = npc->alt_route_ticks;
        const struct swat3_vec3 goal = npc->alt_goal;
        const int goal_ok = isfinite(goal.x) && isfinite(goal.y) && isfinite(goal.z);
        state->alt_goal = goal;
        const uint8_t route_phase = (npc->alt_route == 1u || npc->alt_route == 2u) ? npc->alt_route : 0u;
        state->alt_route = (route_phase != 0u && state->alt_door_idx != -1 &&
                            state->alt_route_ticks > 0u && goal_ok) ? route_phase : 0u;
        if (npc->alt_route != 0u && state->alt_route == 0u) {
            state->alt_door_idx = -1;
            state->alt_route_ticks = 0u;
            state->alt_goal = (struct swat3_vec3){0};
        }
    }
}

int swat3_tactical_graph_same_group(const struct swat3_tactical_graph *tg,
                                   size_t a, size_t b)
{
    if (!tg)
        return 0;
    return a != b && a < SWAT3_TAC_MAX_NPCS && b < SWAT3_TAC_MAX_NPCS &&
           tg->npc[a].group_idx >= 0 && tg->npc[a].group_idx == tg->npc[b].group_idx;
}
