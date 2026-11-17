/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/replay: deterministic state hashing for replay/lockstep (D-009,
 * MASTER-PLAN §5 "Determinism", §8 L0-5). Streaming FNV-1a/64 over a
 * canonical field serialization: every scalar is written endianness-stable
 * (shift-based little-endian), floats as their IEEE-754 bit pattern, and
 * each logical field is preceded by a 1-byte domain tag so adjacent values
 * can never blur into one another. Same input sequence (events + tick
 * rhythm) over the same build ⇒ bit-identical digest — that property is
 * anchored in ctest (tests/test_replay.c + `swat3port --replay N`).
 *
 * Extension point: when the sim lands (L2), its per-tick state joins the
 * canonical mix via new tagged fields — the replay test then covers sim
 * state automatically. Cross-build digest equality (x86_64 vs ARM64) is
 * an L5 lockstep concern and needs the FP policy decision first; at L0
 * the guarantee is per-build (same binary, same hash). */
#ifndef SWAT3_REPLAY_H
#define SWAT3_REPLAY_H

#include <stddef.h>
#include <stdint.h>

/* FNV-1a/64 parameters (published test vectors guard them in tests). */
#define SWAT3_REPLAY_FNV_OFFSET 0xcbf29ce484222325ULL
#define SWAT3_REPLAY_FNV_PRIME 0x00000100000001b3ULL

struct swat3_replay {
  uint64_t h; /* running FNV-1a state */
};

void swat3_replay_init(struct swat3_replay *r);

/* Canonical scalar mixes. Each writes the domain tag then the value's
 * canonical bytes; different tags never collide. */
void swat3_replay_mix_u8(struct swat3_replay *r, uint8_t tag, uint8_t v);
void swat3_replay_mix_u32(struct swat3_replay *r, uint8_t tag, uint32_t v);
void swat3_replay_mix_u64(struct swat3_replay *r, uint8_t tag, uint64_t v);
void swat3_replay_mix_i32(struct swat3_replay *r, uint8_t tag, int32_t v);
void swat3_replay_mix_f32(struct swat3_replay *r, uint8_t tag, float v);
void swat3_replay_mix_f64(struct swat3_replay *r, uint8_t tag, double v);

/* Untagged raw byte mix (test vectors, bulk payloads). */
void swat3_replay_mix_mem(struct swat3_replay *r, const void *p, size_t n);

/* THE canonical per-tick state (L0: tick number + the input layer's
 * per-tick output; the sim appends its fields from L2 on). Call exactly
 * once per simulated tick, in tick order — the hash is the engine-side
 * replay identity the determinism gate compares. */
void swat3_replay_mix_tick(struct swat3_replay *r, uint64_t tickno,
                           uint32_t actions, float move_x, float move_y,
                           float look_dx, float look_dy);

/* Final digest (the running FNV-1a state — FNV needs no finalization). */
uint64_t swat3_replay_digest(const struct swat3_replay *r);

#endif
