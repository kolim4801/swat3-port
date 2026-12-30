/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "ui/career.h"
#include "core/replay.h"
#include "sim/sim.h"
#include "sim/swat4_equip.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#define fsync _commit
#endif

#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

static const char save_header[] = "SWAT3PORT-CAREER 4";

static int read_line(FILE *file, char *line, size_t capacity)
{
  size_t used = 0;
  int ch;
  while ((ch = fgetc(file)) != '\n') {
    if (ch < ' ' || ch == 127 || used + 1 >= capacity)
      return -1;
    line[used++] = (char)ch;
  }
  line[used] = '\0';
  return used ? 0 : -1;
}

static uint64_t catalog_prefix(const struct swat3_sim *sim, size_t count)
{
  struct swat3_replay hash;
  swat3_replay_init(&hash);
  for (size_t i = 0; i < count; i++) {
    const char *name = sim->missions[i].map_name;
    swat3_replay_mix_mem(&hash, name, strlen(name) + 1);
  }
  return swat3_replay_digest(&hash);
}

static int parse_score(const char *points, int limit)
{
  if (!isdigit((unsigned char)points[0]))
    return -1;
  char *end;
  errno = 0;
  long score = strtol(points, &end, 10);
  return errno || *end || score < 0 || score > limit ? -1 : (int)score;
}

static int read_number(FILE *file, int limit)
{
  char line[12];
  return read_line(file, line, sizeof line) == 0 ? parse_score(line, limit) : -1;
}

static int read_key(FILE *file, char *key, size_t size)
{
  if (read_line(file, key, size) != 0)
    return -1;
  if (strcmp(key, "-") == 0)
    key[0] = '\0';
  return 0;
}

static int read_loadout(FILE *file, struct swat3_career_loadout *loadout)
{
  if (read_key(file, loadout->primary, sizeof loadout->primary) != 0 ||
      read_key(file, loadout->sidearm, sizeof loadout->sidearm) != 0 ||
      read_key(file, loadout->camo, sizeof loadout->camo) != 0)
    return -1;
  int squad = read_number(file, 6);
  int roe = read_number(file, SWAT3_ROE_DYNAMIC);
  if (squad < 1 || roe < 0)
    return -1;
  uint8_t seen[SWAT3_ROSTER_COUNT] = {0};
  for (size_t slot = 0; slot < sizeof loadout->officers; slot++) {
    int officer = read_number(file, SWAT3_ROSTER_COUNT - 1);
    if (officer < 1 || seen[officer])
      return -1;
    seen[officer] = 1;
    loadout->officers[slot] = (uint8_t)officer;
  }
  loadout->squad = (uint8_t)squad;
  loadout->roe = (uint8_t)roe;
  return 0;
}

int swat3_career_load(struct swat3_career *career, const struct swat3_sim *sim,
                      const char *path)
{
  if (!path || !*path || strlen(path) >= sizeof career->path || !swat3_sim_career_count(sim))
    return -1;

  struct swat3_career saved = {0};
  strcpy(saved.path, path);
  FILE *file = fopen(path, "r");
  if (!file) {
    if (errno != ENOENT)
      return -1;
    *career = saved;
    return 0;
  }

  char header[sizeof save_header];
  char mission[sizeof sim->missions[0].map_name];
  char fingerprint[17];
  char points[32], latest[8];
  int header_ok = read_line(file, header, sizeof header) == 0;
  int legacy = header_ok && strcmp(header, "SWAT3PORT-CAREER 1") == 0;
  int with_medals = header_ok && strcmp(header, save_header) == 0;
  int with_loadout = header_ok && strcmp(header, "SWAT3PORT-CAREER 3") == 0;
  int valid = header_ok && (legacy || with_medals || with_loadout ||
                            strcmp(header, "SWAT3PORT-CAREER 2") == 0) &&
              read_line(file, mission, sizeof mission) == 0 &&
              read_line(file, fingerprint, sizeof fingerprint) == 0 &&
              read_line(file, points, sizeof points) == 0 &&
              (legacy || read_line(file, latest, sizeof latest) == 0);
  if (valid && with_medals) {
    int medals = read_number(file, 0x0f);
    with_loadout = read_number(file, 1);
    valid = medals >= 0 && with_loadout >= 0;
    if (valid)
      saved.medals_mask = (uint8_t)medals;
  }
  valid = valid && (!with_loadout || read_loadout(file, &saved.loadout) == 0) &&
          fgetc(file) == EOF && !ferror(file);
  if (fclose(file) != 0 || !valid)
    return -1;

  int score = parse_score(points, INT_MAX);
  int last = legacy ? -1 : parse_score(latest, 100);
  if (score < 0 || (!legacy && (last < 0 || last > score)))
    return -1;

  for (size_t i = 0; i < swat3_sim_career_count(sim); i++) {
    if (strcmp(mission, sim->missions[i].map_name) == 0) {
      char expected[sizeof fingerprint];
      snprintf(expected, sizeof expected, "%016" PRIx64, catalog_prefix(sim, i + 1));
      if (strcmp(expected, fingerprint) != 0 || (uint64_t)score > UINT64_C(100) * (i + 1))
        return -1;
      saved.next = i + 1;
      saved.total_score = score;
      saved.last_score = legacy && i == 0 ? score : last;
      *career = saved;
      return 0;
    }
  }
  return -1;
}

static int write_loadout(FILE *file, const struct swat3_career_loadout *loadout)
{
  return fprintf(file, "%s\n%s\n%s\n%d\n%d\n%d\n%d\n%d\n%d\n%d\n",
                 loadout->primary[0] ? loadout->primary : "-",
                 loadout->sidearm[0] ? loadout->sidearm : "-",
                 loadout->camo[0] ? loadout->camo : "-",
                 loadout->squad, loadout->roe,
                 loadout->officers[0], loadout->officers[1], loadout->officers[2],
                 loadout->officers[3], loadout->officers[4]) >= 0;
}

static int replace_progress(const struct swat3_career *career, const struct swat3_sim *sim)
{
  char temp[sizeof career->path + sizeof ".XXXXXX"];
  snprintf(temp, sizeof temp, "%s.XXXXXX", career->path);
  int fd = mkstemp(temp);
  if (fd < 0)
    return -1;

  FILE *file = fdopen(fd, "w");
  int ok = 0;
  if (file) {
    const char *name = sim->missions[career->next - 1].map_name;
    ok = fprintf(file, "%s\n%s\n%016" PRIx64 "\n%d\n%d\n%d\n%d\n", save_header, name,
                 catalog_prefix(sim, career->next), career->total_score, career->last_score,
                 career->medals_mask, career->loadout.squad != 0) >= 0 &&
         (!career->loadout.squad || write_loadout(file, &career->loadout)) &&
         fflush(file) == 0 && fsync(fd) == 0;
    if (fclose(file) != 0)
      ok = 0;
  } else {
    close(fd);
  }
  if (ok && rename(temp, career->path) == 0)
    return 0;
  unlink(temp);
  return -1;
}

static int save_progress(struct swat3_career *career, const struct swat3_sim *sim)
{
  /* Serialize the read and replacement so another game cannot lose progress. */
  char lock_path[sizeof career->path + sizeof ".lock"];
  snprintf(lock_path, sizeof lock_path, "%s.lock", career->path);
  int fd = open(lock_path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0)
    return -1;
#ifdef _WIN32
  OVERLAPPED lock = {0};
#else
  struct flock lock = {.l_type = F_WRLCK, .l_whence = SEEK_SET};
#endif
  int result = -1;
#ifdef _WIN32
  if (LockFileEx((HANDLE)_get_osfhandle(fd), LOCKFILE_EXCLUSIVE_LOCK, 0, 1, 0, &lock)) {
#else
  if (fcntl(fd, F_SETLKW, &lock) == 0) {
#endif
    struct swat3_career saved = {0};
    if (swat3_career_load(&saved, sim, career->path) == 0) {
      if (saved.next >= career->next) {
        *career = saved;
        result = 0;
      } else {
        result = replace_progress(career, sim);
      }
    }
  }
  close(fd);
  return result;
}

static int can_finish_assignment(const struct swat3_career *career, const struct swat3_sim *sim)
{
  return sim && sim->loaded && !sim->scenario_path[0] &&
         career->next < swat3_sim_career_count(sim) && sim->current_mission == career->next &&
         !sim->score.mission_failed && sim->player.health > 0;
}

static void award_career_medals(struct swat3_career *career, const struct swat3_sim *sim)
{
  if (!career || !sim)
    return;
  career->last_awarded_medal = 0u;
  const int sc = career->last_score;
  const uint8_t prev = career->medals_mask;
  if (sc == 100 && sim->score.officers_injured == 0 && sim->score.officers_down == 0)
    career->medals_mask |= 1u;
  if (sc >= 95)
    career->medals_mask |= 2u;
  if (sc >= 85 && sim->score.suspects_total > 0 &&
      sim->score.suspects_arrested >= sim->score.suspects_total)
    career->medals_mask |= 4u;
  size_t total_m = swat3_sim_career_count(sim);
  if (total_m > 0u && career->next >= total_m &&
      (size_t)career->total_score >= 75u * total_m)
    career->medals_mask |= 8u;
  uint8_t added = (uint8_t)(career->medals_mask & ~prev);
  for (int b = 0; b < 4; b++) {
    if (added & (1u << b)) {
      career->last_awarded_medal = (uint8_t)(b + 1);
      break;
    }
  }
}

const char *swat3_career_medal_name(int medal_1based)
{
  switch (medal_1based) {
  case 1: return "Medal of Valor";
  case 2: return "Police Medal";
  case 3: return "Police Star";
  case 4: return "Police Commission Unit Citation";
  default: return "";
  }
}

const char *swat3_career_medal_movie(int medal_1based)
{
  switch (medal_1based) {
  case 1: return "medal1_crop_final.avi";
  case 2: return "medal2_crop_final.avi";
  case 3: return "medal3_crop_final.avi";
  case 4: return "medal4_crop_final.avi";
  default: return NULL;
  }
}

static void finish_assignment(struct swat3_career *career, const struct swat3_sim *sim)
{
  int score = sim->score.total_score;
  if (score < 0) score = 0;
  if (score > 100) score = 100;
  career->last_score = score;
  if (score > 0)
    career->total_score = career->total_score > INT_MAX - score
                        ? INT_MAX : career->total_score + score;
  career->next++;
  award_career_medals(career, sim);
  career->save_failed = !career->path[0] || save_progress(career, sim) != 0;
}

void swat3_career_finish(struct swat3_career *career, const struct swat3_sim *sim)
{
  if (!can_finish_assignment(career, sim) || !sim->score.mission_complete)
    return;
  if ((sim->swat4.flags & SWAT4_SIM_ACTIVE) &&
      sim->score.total_score < swat4_difficulty_required_score(swat3_sim_get_difficulty(sim)))
    return;
  finish_assignment(career, sim);
}

int swat3_career_can_finish_training(const struct swat3_career *career,
                                     const struct swat3_sim *sim)
{
  return can_finish_assignment(career, sim) && swat3_sim_empty_training_complete(sim);
}

void swat3_career_finish_training(struct swat3_career *career, const struct swat3_sim *sim)
{
  if (swat3_career_can_finish_training(career, sim))
    finish_assignment(career, sim);
}

static int ensure_directory(const char *path)
{
#ifdef _WIN32
  if (_mkdir(path) == 0)
#else
  if (mkdir(path, 0700) == 0)
#endif
    return 0;
  struct stat info;
  return errno == EEXIST && stat(path, &info) == 0 && S_ISDIR(info.st_mode) ? 0 : -1;
}

int swat3_career_default_path(char path[SWAT3_CAREER_PATH_SIZE],
                              const struct swat3_sim *sim)
{
  if (!swat3_sim_career_count(sim))
    return -1;
  const char *xdg = getenv("XDG_DATA_HOME");
  char root[SWAT3_CAREER_PATH_SIZE];
  if (xdg && xdg[0] == '/') {
    int size = snprintf(root, sizeof root, "%s", xdg);
    if (size < 0 || (size_t)size >= sizeof root || ensure_directory(root) != 0)
      return -1;
  } else {
    const char *home = getenv("HOME");
    if (!home || home[0] != '/')
      return -1;
    int size = snprintf(root, sizeof root, "%s/.local", home);
    if (size < 0 || (size_t)size + sizeof "/share" > sizeof root ||
        ensure_directory(root) != 0)
      return -1;
    memcpy(root + size, "/share", sizeof "/share");
    if (ensure_directory(root) != 0)
      return -1;
  }
  char dir[SWAT3_CAREER_PATH_SIZE];
  int size = snprintf(dir, sizeof dir, "%s/swat3port", root);
  if (size < 0 || (size_t)size >= sizeof dir || ensure_directory(dir) != 0)
    return -1;
  /* Scope a combined save to the full prelude and its first continuation.
   * Later append packs can extend that career using the same save. */
  const size_t save_prefix = sim->career_prelude_missions + 1;
  size = snprintf(path, SWAT3_CAREER_PATH_SIZE, "%s/career-%016" PRIx64 ".save",
                  dir, catalog_prefix(sim, save_prefix));
  return size >= 0 && size < SWAT3_CAREER_PATH_SIZE ? 0 : -1;
}
