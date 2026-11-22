/* SPDX-License-Identifier: GPL-3.0-or-later */
/* text: shared lookup & override resolution over strings.dat, MenuStrings.dat,
 * modstrings.dat, modmenustrings.dat, and mission-local data/strings.dat. */
#ifndef SWAT3_SIM_TEXT_H
#define SWAT3_SIM_TEXT_H

#include <stddef.h>

#include "fmt/shell.h"

struct swat3_vfs;

struct swat3_text_catalog {
  struct swat3_shell_strings global_base;
  struct swat3_shell_strings menu_base;
  struct swat3_shell_strings *mod_global;
  size_t nmod_global, cap_mod_global;
  struct swat3_shell_strings *mod_menu;
  size_t nmod_menu, cap_mod_menu;
  struct swat3_shell_strings mission_local;
  int has_mission_local;
  int loaded;
};

void swat3_text_init(struct swat3_text_catalog *cat);
void swat3_text_free(struct swat3_text_catalog *cat);

/* Load base global/menu string tables plus modstrings.dat / modmenustrings.dat
 * overlays in mount order (later mounted mods override earlier ones). */
int swat3_text_load(struct swat3_text_catalog *cat, struct swat3_vfs *vfs);

/* Load or clear the optional per-mission string overlay (data/strings.dat).
 * Parse errors in optional mission strings are ignored gracefully. */
void swat3_text_clear_mission(struct swat3_text_catalog *cat);
void swat3_text_load_mission(struct swat3_text_catalog *cat, struct swat3_vfs *vfs,
                             const char *map, int allow_loose);

/* Strip a single leading '$' or '#' prefix when followed by key characters. */
const char *swat3_text_strip_prefix(const char *token);

/* Priority: mission_local -> mod_global (latest mount first) -> global_base. */
const char *swat3_text_find_global(const struct swat3_text_catalog *cat, const char *key);

/* Priority: mod_menu (latest mount first) -> menu_base. */
const char *swat3_text_find_menu(const struct swat3_text_catalog *cat, const char *key);

/* Lookup global tables first, then menu tables (strips leading '$' / '#'). */
const char *swat3_text_find(const struct swat3_text_catalog *cat, const char *key);

/* Resolve key across shared tables, or format "<stripped_key> not found"
 * into scratch (returns NULL only if scratch is NULL or cap == 0). */
const char *swat3_text_resolve(const struct swat3_text_catalog *cat, const char *key,
                               char *scratch, size_t cap);

/* Resolve a CON/shell token: tokens prefixed with '#' or '$' resolve via
 * swat3_text_resolve; bare tokens check shared tables then return token. */
const char *swat3_text_resolve_con_label(const struct swat3_text_catalog *cat,
                                         const char *token, char *scratch, size_t cap);

/* Convert literal "\n" two-character escapes into LF while keeping inline
 * "[brackets]", "//", and physical line breaks intact. Returns written bytes. */
size_t swat3_text_unescape_display(const char *src, char *dst, size_t cap);

#endif
