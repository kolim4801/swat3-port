/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/replay (L0-5): FNV-1a/64 streaming hash, canonical field bytes. */
#include "core/replay.h"

#include <string.h>

static void mix_byte(struct swat3_replay *r, uint8_t b)
{
  r->h ^= b;
  r->h *= SWAT3_REPLAY_FNV_PRIME;
}

static void mix_tag(struct swat3_replay *r, uint8_t tag)
{
  mix_byte(r, tag);
}

/* Endianness-stable width serialization: least significant byte first,
 * built from shifts only — identical bytes on LE and BE targets. */
static void mix_u64_bytes(struct swat3_replay *r, uint64_t v)
{
  for (int i = 0; i < 8; i++)
    mix_byte(r, (uint8_t)(v >> (8 * i)));
}

static void mix_u32_bytes(struct swat3_replay *r, uint32_t v)
{
  for (int i = 0; i < 4; i++)
    mix_byte(r, (uint8_t)(v >> (8 * i)));
}

void swat3_replay_init(struct swat3_replay *r)
{
  r->h = SWAT3_REPLAY_FNV_OFFSET;
}

void swat3_replay_mix_u8(struct swat3_replay *r, uint8_t tag, uint8_t v)
{
  mix_tag(r, tag);
  mix_byte(r, v);
}

void swat3_replay_mix_u32(struct swat3_replay *r, uint8_t tag, uint32_t v)
{
  mix_tag(r, tag);
  mix_u32_bytes(r, v);
}

void swat3_replay_mix_u64(struct swat3_replay *r, uint8_t tag, uint64_t v)
{
  mix_tag(r, tag);
  mix_u64_bytes(r, v);
}

void swat3_replay_mix_i32(struct swat3_replay *r, uint8_t tag, int32_t v)
{
  /* signed->unsigned conversion is modulo 2^32 (well-defined): the
   * two's-complement bit pattern, stable across targets. */
  swat3_replay_mix_u32(r, tag, (uint32_t)v);
}

void swat3_replay_mix_f32(struct swat3_replay *r, uint8_t tag, float v)
{
  uint32_t bits;
  memcpy(&bits, &v, sizeof bits);
  swat3_replay_mix_u32(r, tag, bits);
}

void swat3_replay_mix_f64(struct swat3_replay *r, uint8_t tag, double v)
{
  uint64_t bits;
  memcpy(&bits, &v, sizeof bits);
  swat3_replay_mix_u64(r, tag, bits);
}

void swat3_replay_mix_mem(struct swat3_replay *r, const void *p, size_t n)
{
  const uint8_t *b = p;
  for (size_t i = 0; i < n; i++)
    mix_byte(r, b[i]);
}

void swat3_replay_mix_tick(struct swat3_replay *r, uint64_t tickno,
                           uint32_t actions, float move_x, float move_y,
                           float look_dx, float look_dy)
{
  swat3_replay_mix_u64(r, 'T', tickno);
  swat3_replay_mix_u32(r, 'A', actions);
  swat3_replay_mix_f32(r, 'X', move_x);
  swat3_replay_mix_f32(r, 'Y', move_y);
  swat3_replay_mix_f32(r, 'x', look_dx);
  swat3_replay_mix_f32(r, 'y', look_dy);
}

uint64_t swat3_replay_digest(const struct swat3_replay *r)
{
  return r->h;
}
