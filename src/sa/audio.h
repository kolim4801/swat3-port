/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Presentation-only playback. No device/mixer state enters the simulation. */
#ifndef SWAT3_AUDIO_H
#define SWAT3_AUDIO_H

#include "sim/sim.h"

#define SWAT3_AUDIO_RATE SWAT3_SA_SAMPLE_RATE
struct swat3_audio;
struct swat3_voip;
struct swat3_scene_sprite_state;
struct swat3_scene_checkpoint;

struct swat3_audio *swat3_audio_create(struct swat3_vfs *vfs);
/* Mount optional SWAT 4 / Stetchkov audio corpus (.ogg streams, .uax, Speakers/Conversations INIs). */
int swat3_audio_mount_swat4(struct swat3_audio *a, const char *swat4_root);
int swat3_audio_swat4_conversation(struct swat3_audio *a, const char *conv_name);
/* Failure enables a silent tick clock so radio/captions continue to finish.
 * Instances never opened retain explicit offline mixing for tests/tools. */
int swat3_audio_open(struct swat3_audio *a);
void swat3_audio_destroy(struct swat3_audio *a);
struct swat3_audio_callback_stats {
  uint64_t callbacks, frames, late_starts, mix_over_budget, max_gap;
  uint64_t frequency;
};
/* Optional callback timing. Enable before opening the device. */
void swat3_audio_enable_callback_stats(struct swat3_audio *a);
struct swat3_audio_callback_stats swat3_audio_get_callback_stats(struct swat3_audio *a);
/* Main thread only. Compatible with sim.sound_sink; never mutates sim. */
void swat3_audio_event(void *ctx, enum swat3_sa_event_kind kind,
                      struct swat3_vec3 pos, int weapon, const char *message);
void swat3_audio_update(struct swat3_audio *a, const struct swat3_sim *sim,
                       int playing, int local_slot);
void swat3_audio_prewarm_mission(struct swat3_audio *a, const struct swat3_sim *sim, int playing);
/* Main thread only. Silence the mixer without consuming voice or music samples. */
void swat3_audio_set_paused(struct swat3_audio *a, int paused);
/* Scale sound effects (0..100), music (0..100), and radio/dialog (0..100). */
void swat3_audio_set_volumes(struct swat3_audio *a, int sound_vol, int music_vol, int dialog_vol);
void swat3_audio_menu(struct swat3_audio *a, int activate);
/* Select whether shell UI/music prefers SWAT 4 or original SWAT 3 audio when both are mounted. */
void swat3_audio_set_shell_swat4(struct swat3_audio *a, int is_swat4);
/* Select looping shell/briefing/debrief music when not in gameplay ("" = silence). */
void swat3_audio_shell_music(struct swat3_audio *a, const char *cue);
/* Loading audio runs independently while the main thread prepares a mission.
 * An absent cue gives a silent loading interval. Returns 1 if a cue opens. */
int swat3_audio_begin_loading(struct swat3_audio *a, const char *map, const char *cue);
void swat3_audio_end_loading(struct swat3_audio *a);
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
/* Optional per-entity presentation state, valid until the next update. */
const struct swat3_scene_sprite_state *swat3_audio_sprite_state(
    const struct swat3_audio *a, const struct swat3_sim *sim);
/* Capture the scheduler at a tick boundary for a co-op welcome. The return
 * value is the populated byte length. Restore before applying new input. */
size_t swat3_audio_export_scene(struct swat3_audio *a, const struct swat3_sim *sim,
                                struct swat3_scene_checkpoint *out);
int swat3_audio_import_scene(struct swat3_audio *a, const struct swat3_sim *sim,
                             const struct swat3_scene_checkpoint *checkpoint, size_t length);
/* Current spoken radio subtitle, valid until the next update. */
const char *swat3_audio_caption(const struct swat3_audio *a);
/* Streaming movie audio ring buffer mixed gently into main stereo output. */
void swat3_audio_movie_push(struct swat3_audio *a, const int16_t *pcm,
                            size_t frames, unsigned rate, unsigned channels);
void swat3_audio_movie_clear(struct swat3_audio *a);
/* Main-thread voice pump. A NULL transport releases the capture and queues. */
void swat3_audio_update_voip(struct swat3_audio *a, struct swat3_voip *v, int talk);
/* Device callback/offline renderer. Do not call concurrently with an open device. */
void swat3_audio_mix(struct swat3_audio *a, int16_t *lr, size_t frames);

#endif
