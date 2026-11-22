/* SPDX-License-Identifier: GPL-3.0-or-later */
/* movescript: clean-room reader & deterministic runner for movescript.dat. */
#include "sim/movescript.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fmt/mission.h"
#include "sim/sim.h"
#include "vfs/vfs.h"

static char ms_lo(char c)
{
  return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int ms_ieq(const char *a, const char *b)
{
  if (!a || !b)
    return 0;
  while (*a && *b) {
    if (ms_lo(*a) != ms_lo(*b))
      return 0;
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

static int ms_copy_trim(char *dst, size_t cap, const char *s, const char *e)
{
  while (s < e && (*s == ' ' || *s == '\t'))
    s++;
  while (e > s && (e[-1] == ' ' || e[-1] == '\t'))
    e--;
  size_t len = (size_t)(e - s);
  if (len >= cap)
    return -1;
  if (len > 0)
    memcpy(dst, s, len);
  dst[len] = '\0';
  return 0;
}

static int ms_parse_float(const char *s, float *out)
{
  if (!s || !*s)
    return -1;
  char *end = NULL;
  double v = strtod(s, &end);
  if (end == s)
    return -1;
  while (*end == ' ' || *end == '\t')
    end++;
  if (*end != '\0' || !isfinite(v) || v < 0.0 || v > 86400.0)
    return -1;
  *out = (float)v;
  return 0;
}

static int ms_split_action(const char *action, struct swat3_movescript_step *step)
{
  if (!action || !*action)
    return -1;
  const char *lp = strchr(action, '(');
  if (!lp) {
    if (strchr(action, ')'))
      return -1;
    return ms_copy_trim(step->verb, sizeof step->verb, action, action + strlen(action));
  }
  size_t alen = strlen(action);
  if (action[alen - 1u] != ')')
    return -1;
  if (lp == action || ms_copy_trim(step->verb, sizeof step->verb, action, lp) != 0 ||
      !step->verb[0])
    return -1;
  const char *inside = lp + 1;
  const char *iend = action + alen - 1u;
  const char *comma = NULL;
  for (const char *p = inside; p < iend; p++) {
    if (*p == ',' && !comma)
      comma = p;
  }
  if (!comma)
    return ms_copy_trim(step->arg1, sizeof step->arg1, inside, iend);
  if (ms_copy_trim(step->arg1, sizeof step->arg1, inside, comma) != 0)
    return -1;
  return ms_copy_trim(step->arg2, sizeof step->arg2, comma + 1, iend);
}

int swat3_movescript_parse(const char *text, size_t len, struct swat3_movescript *out)
{
  if (!out)
    return -1;
  memset(out, 0, sizeof *out);
  if (!text || !len)
    return -1;

  struct swat3_mission_text doc;
  if (swat3_fmt_parse_mission_text(text, len, SWAT3_MOVE_SCRIPT, &doc, NULL) != 0)
    return -1;

  struct swat3_movescript_step *steps = NULL;
  size_t nsteps = 0, cap = 0;

  for (size_t b = 0; b < doc.nblocks; b++) {
    const struct swat3_mission_block *blk = &doc.blocks[b];
    if (blk->section != SWAT3_SECTION_SCRIPT)
      continue;
    for (size_t r = 0; r < blk->nrows; r++) {
      const struct swat3_mission_row *row = &doc.rows[blk->first_row + r];
      if (!row->nfields)
        goto fail;
      const char *op = doc.fields[row->first_field];
      struct swat3_movescript_step step;
      memset(&step, 0, sizeof step);

      if (ms_ieq(op, "Stop")) {
        if (row->nfields != 1u)
          goto fail;
        step.op = SWAT3_MS_STOP;
      } else if (ms_ieq(op, "Sleep")) {
        if (row->nfields != 2u || ms_parse_float(doc.fields[row->first_field + 1u], &step.sleep_sec) != 0)
          goto fail;
        step.op = SWAT3_MS_SLEEP;
      } else if (ms_ieq(op, "Cmd")) {
        if (row->nfields != 3u && row->nfields != 5u)
          goto fail;
        if (ms_copy_trim(step.target, sizeof step.target,
                         doc.fields[row->first_field + 1u],
                         doc.fields[row->first_field + 1u] + strlen(doc.fields[row->first_field + 1u])) != 0 ||
            !step.target[0])
          goto fail;
        if (ms_split_action(doc.fields[row->first_field + 2u], &step) != 0)
          goto fail;
        if (row->nfields == 5u) {
          if (!ms_ieq(doc.fields[row->first_field + 3u], "wait") ||
              ms_parse_float(doc.fields[row->first_field + 4u], &step.wait_sec) != 0)
            goto fail;
        }
        step.op = SWAT3_MS_CMD;
      } else {
        goto fail;
      }

      if (nsteps == cap) {
        size_t ncap = cap ? cap * 2u : 16u;
        struct swat3_movescript_step *grown = realloc(steps, ncap * sizeof *steps);
        if (!grown)
          goto fail;
        steps = grown;
        cap = ncap;
      }
      steps[nsteps++] = step;
    }
  }

  swat3_fmt_free_mission_text(&doc);
  if (!nsteps) {
    free(steps);
    return -1;
  }
  out->steps = steps;
  out->nsteps = nsteps;
  return 0;

fail:
  free(steps);
  swat3_fmt_free_mission_text(&doc);
  return -1;
}

int swat3_movescript_load_vfs(struct swat3_vfs *vfs, const char *map_opt,
                              struct swat3_movescript *out)
{
  if (!vfs || !out)
    return -1;
  memset(out, 0, sizeof *out);
  uint8_t *buf = NULL;
  size_t len = 0;
  int rc = -1;
  if (map_opt && *map_opt)
    rc = swat3_vfs_slurp_mission_loose(vfs, map_opt, "data/movescript.dat", &buf, &len);
  if (rc != 0)
    rc = swat3_vfs_slurp(vfs, "SWATDATA/Data/Global/movescript.dat", &buf, &len);
  if (rc != 0)
    rc = swat3_vfs_slurp_basename(vfs, "movescript.dat", &buf, &len);
  if (rc != 0 || !buf) {
    free(buf);
    return -1;
  }
  int parse_rc = swat3_movescript_parse((const char *)buf, len, out);
  free(buf);
  return parse_rc;
}

void swat3_movescript_free(struct swat3_movescript *ms)
{
  if (!ms)
    return;
  free(ms->steps);
  memset(ms, 0, sizeof *ms);
}

void swat3_movescript_start(struct swat3_movescript_runner *r)
{
  if (!r)
    return;
  memset(r, 0, sizeof *r);
  r->move_actor_idx = -2;
  r->active = 1u;
}

static int step_actor_move(struct swat3_movescript_runner *r, struct swat3_sim *sim)
{
  struct swat3_vec3 *pos = NULL;
  float *yaw = NULL;
  if (r->move_actor_idx == -1) {
    if (sim->player.health <= 0)
      return 0;
    pos = &sim->player.pos;
    yaw = &sim->player.yaw_rad;
  } else if (r->move_actor_idx >= 0 && (size_t)r->move_actor_idx < sim->nnpcs) {
    struct swat3_npc *n = &sim->npcs[r->move_actor_idx];
    if (!n->active || n->state == SWAT3_NPC_INCAPACITATED)
      return 0;
    pos = &n->pos;
    yaw = &n->yaw_rad;
  } else {
    return 0;
  }

  float dx = r->move_goal.x - pos->x;
  float dz = r->move_goal.z - pos->z;
  float dist = hypotf(dx, dz);
  if (dist <= 12.0f || r->move_ticks_left == 0u)
    return 0;

  float step = 3.8f;
  if (step > dist)
    step = dist;
  float sx = (dx / dist) * step;
  float sz = (dz / dist) * step;
  if (!swat3_sim_walk(sim, pos, sx, sz) && sx != 0.0f && sz != 0.0f) {
    if (!swat3_sim_walk(sim, pos, sx, 0.0f))
      (void)swat3_sim_walk(sim, pos, 0.0f, sz);
  }
  *yaw = atan2f(dz, dx);
  r->move_ticks_left--;
  return hypotf(r->move_goal.x - pos->x, r->move_goal.z - pos->z) > 12.0f &&
         r->move_ticks_left > 0u;
}

int swat3_movescript_tick(struct swat3_movescript_runner *r,
                          const struct swat3_movescript *ms,
                          struct swat3_sim *sim, uint32_t tick_hz)
{
  if (!r || !ms || !sim || !r->active || r->stopped)
    return 0;
  if (tick_hz == 0u)
    tick_hz = 30u;

  if (r->wait_ticks > 0u) {
    r->wait_ticks--;
    return 1;
  }
  if (r->move_actor_idx >= -1) {
    if (step_actor_move(r, sim))
      return 1;
    r->move_actor_idx = -2;
  }

  while (r->pc < ms->nsteps) {
    const struct swat3_movescript_step *s = &ms->steps[r->pc++];
    if (s->op == SWAT3_MS_STOP) {
      r->active = 0u;
      r->stopped = 1u;
      return 0;
    }
    if (s->op == SWAT3_MS_SLEEP) {
      uint32_t ticks = (uint32_t)ceilf(s->sleep_sec * (float)tick_hz);
      if (ticks > 0u) {
        r->wait_ticks = ticks;
        return 1;
      }
      continue;
    }

    r->executed_cmds++;
    int16_t move_actor = -2;
    struct swat3_vec3 move_goal = {0};
    uint32_t move_ticks = 0u;
    int resolved = swat3_sim_exec_movescript_step(sim, s->target, s->verb,
                                                  s->arg1, s->arg2, s->wait_sec,
                                                  &move_actor, &move_goal,
                                                  &move_ticks, tick_hz);
    if (resolved)
      r->resolved_targets++;
    else
      r->unresolved_targets++;

    if (move_actor >= -1 && move_ticks > 0u) {
      r->move_actor_idx = move_actor;
      r->move_goal = move_goal;
      r->move_ticks_left = move_ticks;
      if (step_actor_move(r, sim))
        return 1;
      r->move_actor_idx = -2;
    }
  }

  r->active = 0u;
  r->stopped = 1u;
  return 0;
}
