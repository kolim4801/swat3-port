/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ai: 4-officer LAPD SWAT Element command AI & suspect/hostage morale FSM. */
#ifndef SWAT3_AI_H
#define SWAT3_AI_H

#include "sim/sim.h"

const char *swat3_ai_component(void);
void swat3_ai_prewarm(const struct swat3_sim *sim);

/* Advance all Element officers, suspects, and hostages by one 30 Hz tick. */
void swat3_ai_step(struct swat3_sim *sim);

/* Apply acoustic/flash/shout stimulus to NPC morale & alertness. */
void swat3_ai_notify_event(struct swat3_sim *sim,
                           enum swat3_sa_event_kind kind,
                           struct swat3_vec3 pos);
void swat3_ai_notify_officer_shout(struct swat3_sim *sim, const struct swat3_npc *officer);
void swat3_ai_notify_gunshot(struct swat3_sim *sim, const struct swat3_kit *kit,
                             struct swat3_vec3 pos);

#endif
