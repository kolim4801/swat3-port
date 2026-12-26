/* SPDX-License-Identifier: GPL-3.0-or-later */

#include "ai/ai.h"
#include "ai/tactical_graph.h"
#include "sim/sim.h"

#include <stdio.h>
#include <stdlib.h>

#define KV(k, v) { (k), (v), (uint16_t)(sizeof(k) - 1u), (uint16_t)(sizeof(v) - 1u) }
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define ENTITY(a) { .model_idx = -1, .nkv = (uint32_t)COUNT(a), .kv = (a) }
#define CHECK(condition)                                                       \
    do {                                                                       \
        if (!(condition)) {                                                    \
            fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #condition);    \
            exit(EXIT_FAILURE);                                                \
        }                                                                      \
    } while (0)

static struct swat3_sim *new_sim(struct swat3_scn_entity *entities, uint32_t count)
{
    struct swat3_sim *sim = calloc(1, sizeof *sim);

    CHECK(sim != NULL);
    CHECK(swat3_sim_init(sim, NULL) == 0);
    sim->scn.entities = entities;
    sim->scn.nentities = count;
    sim->player.health = 100;
    return sim;
}

static void delete_sim(struct swat3_sim *sim)
{
    sim->scn.entities = NULL;
    sim->scn.nentities = 0;
    sim->scn.polys = NULL;
    sim->scn.planes = NULL;
    sim->scn.verts = NULL;
    sim->scn.indices = NULL;
    sim->scn.npolys = sim->scn.nplanes = sim->scn.nverts = sim->scn.ncorners = 0;
    swat3_sim_shutdown(sim);
    free(sim);
}

static void attach_wall_quad(struct swat3_sim *sim, struct swat3_scn_poly *poly,
                             struct swat3_plane *plane, struct swat3_vec3 verts[4],
                             uint32_t indices[4], float x0, float x1,
                             float y0, float y1, float z)
{
    *plane = (struct swat3_plane){0, 0, 1, z};
    verts[0] = (struct swat3_vec3){x0, y0, z};
    verts[1] = (struct swat3_vec3){x1, y0, z};
    verts[2] = (struct swat3_vec3){x1, y1, z};
    verts[3] = (struct swat3_vec3){x0, y1, z};
    for (uint32_t i = 0; i < 4; ++i)
        indices[i] = i;
    *poly = (struct swat3_scn_poly){
        .num_verts = 4, .first_corner = 0, .plane_idx = 0, .flags = 0, .alpha = 255
    };
    sim->scn.polys = poly;
    sim->scn.planes = plane;
    sim->scn.verts = verts;
    sim->scn.indices = indices;
    sim->scn.npolys = 1;
    sim->scn.nplanes = 1;
    sim->scn.nverts = 4;
    sim->scn.ncorners = 4;
    sim->sa.sight_blocks_valid = 0;
}

static void add_suspect(struct swat3_sim *sim, size_t index, const char *name,
                        struct swat3_vec3 pos)
{
    sim->nnpcs = index + 1u;
    sim->npcs[index].active = 1;
    sim->npcs[index].role = SWAT3_ROLE_SUSPECT;
    sim->npcs[index].health = 100;
    sim->npcs[index].morale = 1.0f;
    sim->npcs[index].pos = pos;
    snprintf(sim->npcs[index].name, sizeof sim->npcs[index].name, "%s", name);
}

static void step_ai(struct swat3_sim *sim, unsigned ticks)
{
    for (unsigned i = 0; i < ticks; ++i)
        swat3_ai_step(sim);
}

static int position_is(struct swat3_vec3 pos, float x, float y, float z)
{
    return pos.x == x && pos.y == y && pos.z == z;
}

static float distance_xz_squared(struct swat3_vec3 a, struct swat3_vec3 b)
{
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;

    return dx * dx + dz * dz;
}

static void test_collect_and_archetypes(void)
{
    struct swat3_scn_kv cover[] = {
        KV("classname", "waypointnode"), KV("CoverNode", "1"), KV("origin", "100 0 0")
    };
    struct swat3_scn_kv escape[] = {
        KV("classname", "waypointnode"), KV("EscapeNode", "1"), KV("origin", "300 0 0")
    };
    struct swat3_scn_kv threat[] = {
        KV("classname", "threatnode"), KV("origin", "150 0 50")
    };
    struct swat3_scn_kv patrol_a[] = {
        KV("classname", "PatrolPoint"), KV("origin", "60 0 0")
    };
    struct swat3_scn_kv patrol_b[] = {
        KV("classname", "PatrolPoint"), KV("origin", "160 0 0")
    };
    struct swat3_scn_kv group[] = {
        KV("classname", "info_commandgroup"), KV("TargetName", "grp_alpha"), KV("origin", "120 0 0")
    };
    struct swat3_scn_entity entities[] = {
        ENTITY(cover), ENTITY(escape),
        ENTITY(threat), ENTITY(patrol_a),
        ENTITY(patrol_b), ENTITY(group)
    };
    const char *const names[] = {
        "FairfaxBoss", "BombGuard", "RoamFlanker", "HallPatrol", "StreetThug"
    };
    const int archetypes[] = {
        SWAT4_ARCH_VIP_BOSS, SWAT4_ARCH_OBJECTIVE_GUARD, SWAT4_ARCH_FLANKER,
        SWAT4_ARCH_PATROLLER, SWAT4_ARCH_STANDARD
    };
    struct swat3_sim *sim = new_sim(entities, (uint32_t)COUNT(entities));
    struct swat3_tactical_graph *tg = sim->tac_graph;

    for (size_t i = 0; i < COUNT(names); ++i)
        add_suspect(sim, i, names[i], (struct swat3_vec3){120, 0, 0});

    swat3_tactical_graph_collect(tg, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(tg, sim);
    CHECK(tg->nnodes == 5);
    CHECK(tg->ngroups == 1);
    for (size_t i = 0; i < COUNT(archetypes); ++i)
        CHECK((int)tg->npc[i].archetype == archetypes[i]);
    CHECK(tg->npc[0].is_boss == 1);
    CHECK(swat3_tactical_graph_same_group(tg, 0, 1) == 1);
    delete_sim(sim);
}

static void test_cover_escape_threat_queries(void)
{
    struct swat3_scn_kv exposed[] = {
        KV("classname", "waypointnode"), KV("CoverNode", "1"), KV("origin", "80 0 0")
    };
    struct swat3_scn_kv occluded[] = {
        KV("classname", "waypointnode"), KV("CoverNode", "1"), KV("origin", "120 0 80")
    };
    struct swat3_scn_kv near_escape[] = {
        KV("classname", "waypointnode"), KV("EscapeNode", "1"), KV("origin", "160 0 0")
    };
    struct swat3_scn_kv far_escape[] = {
        KV("classname", "waypointnode"), KV("EscapeNode", "1"), KV("origin", "360 0 0")
    };
    struct swat3_scn_kv threat[] = {
        KV("classname", "threatnode"), KV("origin", "140 0 -40")
    };
    struct swat3_scn_kv blocked_threat[] = {
        KV("classname", "threatnode"), KV("origin", "72 0 56")
    };
    struct swat3_scn_entity entities[] = {
        ENTITY(exposed), ENTITY(occluded),
        ENTITY(near_escape), ENTITY(far_escape),
        ENTITY(blocked_threat), ENTITY(threat)
    };
    struct swat3_sim *sim = new_sim(entities, (uint32_t)COUNT(entities));
    struct swat3_tactical_graph *tg = sim->tac_graph;
    const struct swat3_vec3 from = {120, 0, 20};
    const struct swat3_vec3 origin = {0, 0, 0};
    const struct swat3_vec3 threat_eye = {0, 64, 0};
    struct swat3_vec3 goal;
    struct swat3_scn_poly poly;
    struct swat3_plane plane;
    struct swat3_vec3 verts[4];
    uint32_t indices[4];

    attach_wall_quad(sim, &poly, &plane, verts, indices, 40.0f, 100.0f, 0.0f, 90.0f, 40.0f);
    swat3_tactical_graph_collect(tg, &sim->scn, &sim->sa);

    CHECK(swat3_tactical_graph_find_cover(tg, sim, from, threat_eye, 500.0f, &goal) == 1);
    CHECK(position_is(goal, 120, 0, 80));
    CHECK(swat3_tactical_graph_find_escape(tg, sim, from, origin, 500.0f, &goal) == 1);
    CHECK(position_is(goal, 360, 0, 0));
    CHECK(swat3_tactical_graph_find_threat_post(tg, sim, from, 500.0f, &goal) == 1);
    CHECK(position_is(goal, 140, 0, -40));
    delete_sim(sim);
}

static void test_escape_candidate_order(void)
{
    struct swat3_sim *sim = new_sim(NULL, 0);
    struct swat3_tactical_graph *tg = sim->tac_graph;
    const struct swat3_vec3 from = {120, 0, 0};
    const struct swat3_vec3 threat = {0, 0, 0};
    struct swat3_vec3 goal;
    struct swat3_scn_poly poly;
    struct swat3_plane plane;
    struct swat3_vec3 verts[4];
    uint32_t indices[4];

    attach_wall_quad(sim, &poly, &plane, verts, indices, 200, 400, 0, 90, 40);
    tg->nnodes = 128;
    for (size_t i = 0; i < tg->nnodes; ++i) {
        tg->nodes[i].flags = SWAT3_TAC_NODE_ESCAPE;
        tg->nodes[i].pos = (struct swat3_vec3){130.0f + (float)i, 0, 0};
    }
    tg->nodes[0].pos = (struct swat3_vec3){300, 0, 32};
    tg->nodes[64].pos = (struct swat3_vec3){360, 0, 80};
    tg->nodes[127].pos = (struct swat3_vec3){300, 0, -32};

    CHECK(swat3_tactical_graph_find_escape(tg, sim, from, threat, 500.0f, &goal) == 1);
    CHECK(position_is(goal, 300, 0, 32));
    tg->nodes[0].flags = 0;
    CHECK(swat3_tactical_graph_find_escape(tg, sim, from, threat, 500.0f, &goal) == 1);
    CHECK(position_is(goal, 300, 0, -32));
    delete_sim(sim);
}

static void test_alt_portal_doorway_routing(void)
{
    struct swat3_scn_kv group[] = {
        KV("classname", "info_commandgroup"), KV("TargetName", "grp_alpha"), KV("origin", "90 0 140")
    };
    struct swat3_scn_entity entities[] = { ENTITY(group) };
    struct swat3_sim *sim = new_sim(entities, (uint32_t)COUNT(entities));
    struct swat3_tactical_graph *tg = sim->tac_graph;
    const struct swat3_vec3 start = {180, 0, 140};
    const struct swat3_vec3 alert_pos = {0, 0, 0};
    struct swat3_vec3 goal;
    struct swat3_scn_poly poly;
    struct swat3_plane plane;
    struct swat3_vec3 verts[4];
    uint32_t indices[4];
    int door = -1;
    int saw_stage2 = 0;
    int completed = 0;

    sim->player.pos = (struct swat3_vec3){0, 0, -600};
    sim->player.health = 100;
    sim->ndoors = 2;
    sim->doors[0].locked = 0;
    sim->doors[0].hinge = (struct swat3_vec3){-16, 0, 100};
    sim->doors[0].latch = (struct swat3_vec3){16, 0, 100};
    sim->doors[1].locked = 0;
    /* AI-only ticks do not advance door rotation. */
    sim->doors[1].max_deg = 90.0f;
    sim->doors[1].target_deg = 90.0f;
    sim->doors[1].open_deg = 90.0f;
    sim->doors[1].hinge = (struct swat3_vec3){140, 0, -16};
    sim->doors[1].latch = (struct swat3_vec3){140, 0, 16};
    add_suspect(sim, 0, "StreetThug", (struct swat3_vec3){0, 0, 160});
    add_suspect(sim, 1, "RoamFlanker", start);
    sim->npcs[0].state = SWAT3_NPC_ENGAGING;
    sim->npcs[0].armed = 1;
    sim->npcs[0].yaw_rad = -1.570796f;
    sim->npcs[1].state = SWAT3_NPC_ALERTED;
    sim->npcs[1].armed = 1;
    sim->npc_has_alert[1] = 1;
    sim->npc_alert_pos[1] = alert_pos;

    swat3_tactical_graph_collect(tg, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(tg, sim);
    CHECK(swat3_tactical_graph_select_alt_portal(tg, sim, 1, 0, alert_pos,
                                                &goal, &door) == 1);
    CHECK(door == 1);
    CHECK(goal.x < 140.0f);

    tg->npc[1].alt_route = 0;
    tg->npc[1].alt_route_ticks = 0;
    tg->npc[1].alt_door_idx = -1;
    attach_wall_quad(sim, &poly, &plane, verts, indices, 20.0f, 130.0f, 0.0f, 90.0f, 60.0f);
    step_ai(sim, 1);
    CHECK(tg->npc[1].alt_route == 1);
    CHECK(tg->npc[1].alt_door_idx == 1);
    for (unsigned tick = 1; tick < 120; ++tick) {
        step_ai(sim, 1);
        if (tg->npc[1].alt_route == 2)
            saw_stage2 = 1;
        if (saw_stage2 && tg->npc[1].alt_route == 0 &&
            sim->npcs[1].pos.x < 140.0f &&
            distance_xz_squared(sim->npcs[1].pos, goal) <= 20.0f * 20.0f) {
            completed = 1;
            break;
        }
    }
    CHECK(saw_stage2 == 1);
    CHECK(completed == 1);
    CHECK(sim->npcs[1].pos.x < 140.0f);
    delete_sim(sim);
}

static void test_idle_patrol_acquisition_is_staggered(void)
{
    struct swat3_scn_kv patrol_a[] = {
        KV("classname", "PatrolPoint"), KV("origin", "60 0 0")
    };
    struct swat3_scn_kv patrol_b[] = {
        KV("classname", "PatrolPoint"), KV("origin", "160 0 0")
    };
    struct swat3_scn_entity entities[] = { ENTITY(patrol_a), ENTITY(patrol_b) };
    struct swat3_sim *sim = new_sim(entities, (uint32_t)COUNT(entities));

    sim->player.pos = (struct swat3_vec3){0, 0, -1000};
    for (size_t i = 0; i < 3u; ++i) {
        add_suspect(sim, i, "HallPatrol", (struct swat3_vec3){0, 0, 32.0f * (float)i});
        sim->npcs[i].state = SWAT3_NPC_IDLE;
    }
    swat3_tactical_graph_collect(sim->tac_graph, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(sim->tac_graph, sim);

    for (sim->tick = 0; sim->tick < 3u; ++sim->tick) {
        swat3_ai_step(sim);
        for (size_t i = 0; i < 3u; ++i)
            CHECK(sim->npcs[i].state == (i <= sim->tick ? SWAT3_NPC_PATROL : SWAT3_NPC_IDLE));
    }
    delete_sim(sim);
}

static void test_archetype_routines(void)
{
    struct swat3_scn_kv patrol_a[] = {
        KV("classname", "PatrolPoint"), KV("origin", "60 0 0")
    };
    struct swat3_scn_kv patrol_b[] = {
        KV("classname", "PatrolPoint"), KV("origin", "160 0 0")
    };
    struct swat3_scn_kv escape[] = {
        KV("classname", "waypointnode"), KV("EscapeNode", "1"), KV("origin", "380 0 180")
    };
    struct swat3_scn_entity patrol_entities[] = {
        ENTITY(patrol_a), ENTITY(patrol_b)
    };
    struct swat3_scn_entity boss_entities[] = { ENTITY(escape) };
    const struct swat3_vec3 origin = {0, 0, 0};
    const struct swat3_vec3 distant_player = {0, 0, -1000};
    struct swat3_sim *sim = new_sim(patrol_entities, (uint32_t)COUNT(patrol_entities));

    add_suspect(sim, 0, "HallPatrol", origin);
    sim->npcs[0].state = SWAT3_NPC_IDLE;
    sim->player.pos = distant_player;
    swat3_tactical_graph_collect(sim->tac_graph, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(sim->tac_graph, sim);
    step_ai(sim, 60);
    CHECK(sim->npcs[0].state == SWAT3_NPC_PATROL);
    CHECK(sim->npcs[0].pos.x > 40.0f);
    CHECK(sim->tac_graph->npc[0].patrol_node == 1);
    delete_sim(sim);

    sim = new_sim(NULL, 0u);
    sim->evidence_required = 1;
    sim->score.evidence_total = 1;
    sim->ndrops = 1;
    sim->drops[0].active = 1;
    sim->drops[0].secured = 0;
    sim->drops[0].pos = (struct swat3_vec3){220, 0, 0};
    add_suspect(sim, 0, "BombGuard", origin);
    sim->npcs[0].state = SWAT3_NPC_ALERTED;
    sim->player.pos = distant_player;
    swat3_tactical_graph_collect(sim->tac_graph, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(sim->tac_graph, sim);
    step_ai(sim, 25);
    CHECK(sim->npcs[0].pos.x > 30.0f);
    delete_sim(sim);

    sim = new_sim(boss_entities, (uint32_t)COUNT(boss_entities));
    sim->swat4.flags |= SWAT4_SIM_ACTIVE;
    sim->player.health = 100;
    add_suspect(sim, 0, "FairfaxBoss", (struct swat3_vec3){200, 0, 0});
    sim->npcs[0].state = SWAT3_NPC_ALERTED;
    sim->npcs[0].health = 50;
    sim->npcs[0].morale = 0.55f;
    sim->npcs[0].armed = 1;
    sim->npcs[0].yaw_rad = 3.14159f;
    sim->player.pos = origin;
    swat3_tactical_graph_collect(sim->tac_graph, &sim->scn, &sim->sa);
    swat3_tactical_graph_assign_npcs(sim->tac_graph, sim);
    step_ai(sim, 20);
    CHECK(sim->npcs[0].ai_mode == SWAT3_AI_MODE_FLEEING);
    CHECK(sim->npcs[0].pos.x > 230.0f);
    CHECK(sim->npcs[0].pos.z > 30.0f);
    delete_sim(sim);
}

int main(void)
{
    test_collect_and_archetypes();
    test_cover_escape_threat_queries();
    test_escape_candidate_order();
    test_alt_portal_doorway_routing();
    test_idle_patrol_acquisition_is_staggered();
    test_archetype_routines();
    return EXIT_SUCCESS;
}
