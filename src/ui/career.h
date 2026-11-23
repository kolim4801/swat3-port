/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_CAREER_H
#define SWAT3_CAREER_H

#include <stddef.h>

#include "sim/roster.h"
#include "sim/weapons.h"

#define SWAT3_CAREER_PATH_SIZE 512

struct swat3_sim;

struct swat3_career_loadout {
  char primary[sizeof ((struct swat3_weapon *)0)->key];
  char sidearm[sizeof ((struct swat3_weapon *)0)->key];
  char camo[sizeof ((struct swat3_camo_def *)0)->id];
  uint8_t squad; /* Zero when an older save lacks a deployment loadout. */
  uint8_t officers[5];
  uint8_t roe;
};

struct swat3_career {
  size_t next; /* Catalog index of the first unfinished assignment. */
  int total_score;
  int last_score; /* Last assignment rating, or -1 if an older save lacked it. */
  struct swat3_career_loadout loadout;
  char path[SWAT3_CAREER_PATH_SIZE];
  int save_failed;
  uint8_t medals_mask;        /* bits 0..3 = Medal of Valor .. Police Commission */
  uint8_t last_awarded_medal; /* 1..4 if earned on last finish, else 0 */
};

int swat3_career_load(struct swat3_career *career, const struct swat3_sim *sim,
                      const char *path);
void swat3_career_finish(struct swat3_career *career, const struct swat3_sim *sim);
const char *swat3_career_medal_name(int medal_1based);
const char *swat3_career_medal_movie(int medal_1based);
int swat3_career_can_finish_training(const struct swat3_career *career,
                                     const struct swat3_sim *sim);
void swat3_career_finish_training(struct swat3_career *career, const struct swat3_sim *sim);
int swat3_career_default_path(char path[SWAT3_CAREER_PATH_SIZE],
                              const struct swat3_sim *sim);

#endif
