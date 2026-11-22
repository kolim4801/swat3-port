/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sim/sim.h"
#include "core/log.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CAMPAIGN_PATH "shared/campaign/v1/order.txt"
#define CAMPAIGN_APPEND_PATH "shared/campaign/v1/append.txt"

struct campaign_order {
  const struct swat3_sim *sim;
  struct swat3_mission_entry *missions;
  struct swat3_campaign_chapter *chapters;
  uint8_t *used;
  size_t assigned;
  size_t nch;
};

size_t swat3_sim_career_count(const struct swat3_sim *sim)
{
  if (!sim)
    return 0;
  return sim->career_missions ? sim->career_missions : sim->nmissions;
}

const struct swat3_campaign_chapter *swat3_sim_career_chapter(const struct swat3_sim *sim,
                                                               size_t assignment)
{
  if (!sim || assignment >= swat3_sim_career_count(sim))
    return NULL;
  for (size_t c = sim->nchapters; c > 0; c--)
    if (assignment >= sim->chapters[c - 1].first)
      return &sim->chapters[c - 1];
  return NULL;
}

/* Split the owned buffer into lines, accepting LF and CRLF authoring files. */
static char *line_at(char **cursor)
{
  char *line = *cursor;
  if (!line || !*line)
    return NULL;
  char *end = strchr(line, '\n');
  if (end) {
    *end = '\0';
    *cursor = end + 1;
  } else {
    end = line + strlen(line);
    *cursor = NULL;
  }
  if (end > line && end[-1] == '\r')
    end[-1] = '\0';
  return line;
}

static int printable(const char *s, size_t capacity)
{
  if (!*s || strlen(s) >= capacity)
    return 0;
  for (; *s; s++)
    if ((unsigned char)*s < ' ' || (unsigned char)*s == 127)
      return 0;
  return 1;
}

static int parse_order(struct campaign_order *order, char *data, size_t bytes)
{
  if (memchr(data, 0, bytes))
    return -1;
  char *cursor = data;
  char *header = line_at(&cursor);
  if (!header || strcmp(header, "SWAT3PORT-CAMPAIGN 1") != 0)
    return -1;

  size_t total = order->sim->nmissions;
  size_t first_chapter = order->nch;
  for (char *line; (line = line_at(&cursor));) {
    if (!*line || *line == '#')
      continue;
    if (strncmp(line, "chapter ", 8) == 0) {
      if (order->nch >= total ||
          (order->nch > first_chapter &&
           order->chapters[order->nch - 1].first == order->assigned) ||
          !printable(line + 8, sizeof order->chapters[0].title))
        return -1;
      order->chapters[order->nch].first = order->assigned;
      strcpy(order->chapters[order->nch++].title, line + 8);
    } else if (strncmp(line, "mission ", 8) == 0 && order->nch > first_chapter) {
      const char *name = line + 8;
      if (!printable(name, sizeof order->missions[0].map_name))
        return -1;
      size_t i = 0;
      while (i < total && strcasecmp(name, order->sim->missions[i].map_name) != 0)
        i++;
      if (i == total || order->used[i])
        return -1;
      order->missions[order->assigned++] = order->sim->missions[i];
      order->used[i] = 1;
    } else {
      return -1;
    }
  }
  if (order->nch == first_chapter ||
      order->chapters[order->nch - 1].first == order->assigned)
    return -1;
  return 0;
}

static int append_order(const char *data, size_t bytes, void *ctx)
{
  struct campaign_order *order = ctx;
  if (!order->assigned) {
    swat3_log(SWAT3_LOG_ERROR, "campaign", "missing base campaign order in %s", CAMPAIGN_PATH);
    return -1;
  }
  char *buffer = malloc(bytes + 1);
  if (!buffer)
    return -1;
  memcpy(buffer, data, bytes);
  buffer[bytes] = '\0';
  int rc = parse_order(order, buffer, bytes);
  free(buffer);
  return rc;
}

int swat3_sim_load_campaign(struct swat3_sim *sim)
{
  struct campaign_order order = {.sim = sim};
  const char *path = CAMPAIGN_PATH;
  uint8_t *data = NULL;
  size_t bytes = 0;
  size_t total = sim->nmissions;
  if (swat3_vfs_slurp(sim->vfs, path, &data, &bytes) == 0) {
    order.missions = calloc(total, sizeof *order.missions);
    order.chapters = calloc(total, sizeof *order.chapters);
    order.used = calloc(total, sizeof *order.used);
    if (!total || !order.missions || !order.chapters || !order.used ||
        parse_order(&order, (char *)data, bytes) != 0)
      goto invalid;
  }
  path = CAMPAIGN_APPEND_PATH;
  if (swat3_vfs_visit_path(sim->vfs, path, append_order, &order) != 0)
    goto invalid;
  if (order.assigned) {
    /* The explicit sequence leads the catalog. Keep other maps available
     * through the ordinary single-mission picker and multiplayer. */
    sim->career_missions = order.assigned;
    for (size_t i = 0; i < total; i++)
      if (!order.used[i])
        order.missions[order.assigned++] = sim->missions[i];
    free(sim->missions);
    sim->missions = order.missions;
    sim->chapters = order.chapters;
    sim->nchapters = order.nch;
  }
  free(order.used);
  free(data);
  return 0;

invalid:
  swat3_log(SWAT3_LOG_ERROR, "campaign", "invalid campaign order in %s", path);
  free(order.missions);
  free(order.chapters);
  free(order.used);
  free(data);
  return -1;
}

int swat3_sim_prepend_campaign(struct swat3_sim *sim, const char *title)
{
  if (!sim || !title || sim->loaded || !sim->career_missions ||
      sim->career_missions >= sim->nmissions || !sim->nchapters ||
      !printable(title, sizeof sim->chapters[0].title))
    return -1;

  const size_t prelude = sim->nmissions - sim->career_missions;
  struct swat3_mission_entry *missions = calloc(sim->nmissions, sizeof *missions);
  struct swat3_campaign_chapter *chapters = calloc(sim->nchapters + 1, sizeof *chapters);
  if (!missions || !chapters) {
    free(missions);
    free(chapters);
    return -1;
  }

  /* The explicit campaign loader keeps unlisted maps in catalog order at
   * the end. Move that catalog slice ahead of the authored chapters. */
  memcpy(missions, sim->missions + sim->career_missions, prelude * sizeof *missions);
  memcpy(missions + prelude, sim->missions, sim->career_missions * sizeof *missions);
  strcpy(chapters[0].title, title);
  for (size_t i = 0; i < sim->nchapters; i++) {
    chapters[i + 1] = sim->chapters[i];
    chapters[i + 1].first += prelude;
  }

  free(sim->missions);
  free(sim->chapters);
  sim->missions = missions;
  sim->chapters = chapters;
  sim->nchapters++;
  sim->career_missions = sim->nmissions;
  sim->career_prelude_missions = prelude;
  return 0;
}
