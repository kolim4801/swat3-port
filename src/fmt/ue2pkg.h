/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ue2pkg: clean-room UE2 / Vengeance (v129 / licensee 27) binary package reader. */
#ifndef SWAT3_FMT_UE2PKG_H
#define SWAT3_FMT_UE2PKG_H

#include "fmt/fmt.h"

#include <stddef.h>
#include <stdint.h>

#define SWAT4_UE2_MAGIC 0x9E2A83C1u
#define SWAT4_UE2_RF_HAS_STACK 0x02000000u

enum swat4_ue2_tex_format {
  SWAT4_TEXF_P8 = 0,
  SWAT4_TEXF_DXT1 = 3,
  SWAT4_TEXF_RGB8 = 4,
  SWAT4_TEXF_RGBA8 = 5,
  SWAT4_TEXF_DXT3 = 7,
  SWAT4_TEXF_DXT5 = 8,
  SWAT4_TEXF_L8 = 9,
  SWAT4_TEXF_V8U8 = 12,
  SWAT4_TEXF_BC5 = 13
};

enum swat4_ue2_prop_type {
  SWAT4_PROP_BYTE = 1,
  SWAT4_PROP_INT = 2,
  SWAT4_PROP_BOOL = 3,
  SWAT4_PROP_FLOAT = 4,
  SWAT4_PROP_OBJECT = 5,
  SWAT4_PROP_NAME = 6,
  SWAT4_PROP_STRING = 7,
  SWAT4_PROP_CLASS = 8,
  SWAT4_PROP_ARRAY = 9,
  SWAT4_PROP_STRUCT = 10,
  SWAT4_PROP_VECTOR = 11,
  SWAT4_PROP_ROTATOR = 12,
  SWAT4_PROP_STR = 13,
  SWAT4_PROP_MAP = 14,
  SWAT4_PROP_FIXED_ARRAY = 15
};

struct swat4_ue2_import {
  int32_t class_pkg;
  int32_t class_name;
  int32_t outer_idx;
  int32_t object_name;
};

struct swat4_ue2_export {
  int32_t class_idx;
  int32_t super_idx;
  int32_t outer_idx;
  int32_t object_name;
  uint32_t object_flags;
  int32_t serial_size;
  int32_t serial_offset;
};

struct swat4_ue2_pkg {
  const uint8_t *buf;
  size_t len;
  uint8_t *owned_buf;
  uint16_t version, licensee;
  uint32_t pkg_flags;
  char **names;
  size_t nnames;
  struct swat4_ue2_import *imports;
  size_t nimports;
  struct swat4_ue2_export *exports;
  size_t nexports;
  struct swat4_ue2_export_key *export_index;
};

struct swat4_ue2_prop {
  const char *name;
  const char *struct_name;
  uint8_t type;
  uint8_t bool_val;
  int32_t array_index;
  const uint8_t *data;
  size_t size;
};

typedef int (*swat4_ue2_prop_cb)(const struct swat4_ue2_pkg *pkg,
                                 const struct swat4_ue2_prop *prop,
                                 void *ctx);

int swat4_ue2_read_compact_index(const uint8_t *buf, size_t len,
                                 size_t *pos, int32_t *out);

int swat4_ue2_open_mem(const uint8_t *buf, size_t len, struct swat4_ue2_pkg *out);
int swat4_ue2_open_file(const char *path, struct swat4_ue2_pkg *out);
int swat4_ue2_open_named(const char *install_root, const char *pkg_name,
                         const char *ext_hint, struct swat4_ue2_pkg *out);
void swat4_ue2_close(struct swat4_ue2_pkg *pkg);

const char *swat4_ue2_name(const struct swat4_ue2_pkg *pkg, int32_t idx);
const char *swat4_ue2_obj_name(const struct swat4_ue2_pkg *pkg, int32_t obj_ref);
const char *swat4_ue2_obj_package(const struct swat4_ue2_pkg *pkg, int32_t obj_ref);
const char *swat4_ue2_export_class(const struct swat4_ue2_pkg *pkg, size_t exp_idx);
int swat4_ue2_find_export(const struct swat4_ue2_pkg *pkg, const char *obj_name,
                          const char *class_filter, size_t *out_idx);

/* Resolve start/end offsets of an export's serialized payload (skipping the
 * 12-byte Vengeance prefix when licensee >= 25 and !RF_HasStack, or the
 * Vengeance RF_HasStack FStateFrame header when RF_HasStack is set). */
int swat4_ue2_export_body(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                          size_t *out_pos, size_t *out_end);

/* Walk UE2 Tagged Properties from *pos up to "None", updating *pos past "None".
 * cb may be NULL to simply advance to the binary export body. */
int swat4_ue2_walk_props(const struct swat4_ue2_pkg *pkg, size_t *pos, size_t end,
                         swat4_ue2_prop_cb cb, void *ctx);

int swat4_ue2_prop_compact_ref(const struct swat4_ue2_prop *prop, int32_t *out);
int swat4_ue2_prop_i32(const struct swat4_ue2_prop *prop, int32_t *out);
int swat4_ue2_prop_u8(const struct swat4_ue2_prop *prop, uint8_t *out);
int swat4_ue2_prop_f32(const struct swat4_ue2_prop *prop, float *out);
int swat4_ue2_prop_vec3(const struct swat4_ue2_prop *prop, float out[3]);
int swat4_ue2_prop_rotator(const struct swat4_ue2_prop *prop, int32_t out_pyr[3]);
int swat4_ue2_prop_str(const struct swat4_ue2_prop *prop, char *out, size_t cap);

int swat4_ue2_load_sound(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                         struct swat3_pcm *out);
int swat4_ue2_load_texture(const struct swat4_ue2_pkg *pkg, size_t exp_idx,
                           struct swat3_image *out);
int swat4_ue2_load_texture_resolved(const char *s4_root,
                                    const struct swat4_ue2_pkg *pkg,
                                    size_t exp_idx,
                                    struct swat3_image *out,
                                    unsigned max_dim);
int swat4_ue2_load_texture_world(const char *s4_root,
                                 const struct swat4_ue2_pkg *pkg,
                                 size_t exp_idx,
                                 struct swat3_image *out,
                                 unsigned max_dim);
int swat4_ue2_resolve_material_name(const struct swat4_ue2_pkg *pkg,
                                    int32_t obj_ref,
                                    char *out, size_t out_sz);
int swat4_ue2_get_material_size(const char *s4_root,
                                const struct swat4_ue2_pkg *pkg,
                                int32_t obj_ref,
                                uint32_t *out_w, uint32_t *out_h);

#endif
