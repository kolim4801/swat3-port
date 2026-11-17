/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Presentation-only playback. No device/mixer state enters the simulation. */
#ifndef SWAT3_AUDIO_H
#define SWAT3_AUDIO_H

#include "sim/sim.h"

#define SWAT3_AUDIO_RATE 22050
struct swat3_audio;

struct swat3_audio *swat3_audio_create(struct swat3_vfs *vfs);
/* Failure leaves offline mixing usable; gameplay may continue silently. */
int swat3_audio_open(struct swat3_audio *a);
void swat3_audio_destroy(struct swat3_audio *a);
/* Main thread only. Compatible with sim.sound_sink; never mutates sim. */
void swat3_audio_event(void *ctx, enum swat3_sa_event_kind kind,
                      struct swat3_vec3 pos, int weapon, const char *message);
void swat3_audio_update(struct swat3_audio *a, const struct swat3_sim *sim,
                       int playing, int local_slot);
void swat3_audio_menu(struct swat3_audio *a, int activate);
/* Device callback/offline renderer. Do not call concurrently with an open device. */
void swat3_audio_mix(struct swat3_audio *a, int16_t *lr, size_t frames);

#endif
