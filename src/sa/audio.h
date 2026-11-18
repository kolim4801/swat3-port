/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Presentation-only playback. No device/mixer state enters the simulation. */
#ifndef SWAT3_AUDIO_H
#define SWAT3_AUDIO_H

#include "sim/sim.h"

#define SWAT3_AUDIO_RATE 22050
struct swat3_audio;

struct swat3_audio *swat3_audio_create(struct swat3_vfs *vfs);
/* Failure enables a silent tick clock so radio/captions continue to finish.
 * Instances never opened retain explicit offline mixing for tests/tools. */
int swat3_audio_open(struct swat3_audio *a);
void swat3_audio_destroy(struct swat3_audio *a);
/* Main thread only. Compatible with sim.sound_sink; never mutates sim. */
void swat3_audio_event(void *ctx, enum swat3_sa_event_kind kind,
                      struct swat3_vec3 pos, int weapon, const char *message);
void swat3_audio_update(struct swat3_audio *a, const struct swat3_sim *sim,
                       int playing, int local_slot);
void swat3_audio_menu(struct swat3_audio *a, int activate);
/* Main-thread presentation requests use the asset's noun/verb/case identifiers. */
size_t swat3_audio_dialog(struct swat3_audio *a, const char *noun,
                           const char *verb, const char *variant);
/* Main-thread scene notifications. Causes use the FGD flag bits; 0 is a
 * named-target activation. No input mapping or gameplay outcome is inferred. */
enum swat3_audio_activation {
  SWAT3_AUDIO_TARGET=0, SWAT3_AUDIO_SHOT=8,
  SWAT3_AUDIO_USE=16, SWAT3_AUDIO_TOOLKIT=32
};
void swat3_audio_activate(struct swat3_audio *a, uint32_t entity,
                           enum swat3_audio_activation cause);
void swat3_audio_scene_event(void *ctx, uint32_t entity, unsigned cause);
/* Read-only scheduler query for ray selection; does not arm or consume it. */
int swat3_audio_scene_ready(void *ctx, uint32_t entity, unsigned cause, uint64_t tick);
struct swat3_audio_dialog_stats {
  size_t mission_cues, queued, started, triggers, load_attempts, failed;
  /* Actual cache-miss I/O/decode attempts, negative hits and transient waits. */
  size_t clip_load_attempts, negative_hits, cache_waits;
  size_t script_requests, script_dropped, actor_lines;
};
struct swat3_audio_dialog_stats swat3_audio_dialog_stats(const struct swat3_audio *a);
/* Current spoken radio subtitle, valid until the next update. */
const char *swat3_audio_caption(const struct swat3_audio *a);
/* Device callback/offline renderer. Do not call concurrently with an open device. */
void swat3_audio_mix(struct swat3_audio *a, int16_t *lr, size_t frames);

#endif
