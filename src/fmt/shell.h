/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_FMT_SHELL_H
#define SWAT3_FMT_SHELL_H

#include "fmt/fmt.h"

#define SWAT3_SHELL_NO_INDEX SIZE_MAX

struct swat3_menu_block {
  const char *name;
  size_t line, end_line; /* 1-based physical lines, inclusive */
  size_t parent, subtree_end; /* parent index (or NO_INDEX), exclusive subtree end */
  size_t first_row, end_row, nrows; /* row range including descendants, direct count */
};

struct swat3_menu_row {
  size_t line, block; /* owning block index */
  const char *text;
};

struct swat3_menu_tree {
  struct swat3_menu_block *blocks; /* preorder, including repeated names */
  struct swat3_menu_row *rows; /* source order */
  size_t nblocks, nrows;
  char *storage;
};

/* Text parsers own their results, independent of the input buffer. On error,
 * return -1 and leave the result empty. Optional error_line is 0 for argument
 * and allocation failures, otherwise the 1-based physical line. */
int swat3_fmt_parse_menu(const char *text, size_t len, struct swat3_menu_tree *out,
                         size_t *error_line);
void swat3_fmt_free_menu(struct swat3_menu_tree *tree);

/* Advance over a whitespace-delimited MENU row or prompt header argument.
 * The returned word is a span of len bytes. NULL indicates end of arguments. */
const char *swat3_shell_next_word(const char **cursor, size_t *len);

struct swat3_shell_string {
  const char *key, *value;
  size_t line, end_line; /* different for [key] … [End] sections */
};

struct swat3_shell_strings {
  struct swat3_shell_string *entries; /* source order, duplicates retained */
  size_t nentries;
  char *storage;
};

int swat3_fmt_parse_shell_strings(const char *text, size_t len,
                                  struct swat3_shell_strings *out, size_t *error_line);
void swat3_fmt_free_shell_strings(struct swat3_shell_strings *strings);
const struct swat3_shell_string *swat3_shell_find_string(
    const struct swat3_shell_strings *strings, const char *key);
/* First ASCII case-insensitive match. A miss writes "<key> not found" into
 * scratch and returns it, or returns NULL if scratch is absent or too small. */
const char *swat3_shell_resolve_string(const struct swat3_shell_strings *strings,
                                        const char *key, char *scratch, size_t size);

enum swat3_con_kind {
  SWAT3_CON_PROMPT, SWAT3_CON_CONTROL, SWAT3_CON_MAPKEY, SWAT3_CON_RUN, SWAT3_CON_OTHER
};

struct swat3_con_directive {
  size_t line;
  enum swat3_con_kind kind;
  const char *opcode;
  const char *arg;   /* prompt class, control type, signed key, or script path */
  const char *id;    /* prompt ID, otherwise NULL */
  const char *value; /* remaining arguments; control/mapkey outer quotes removed */
};

struct swat3_con_script {
  struct swat3_con_directive *directives;
  size_t ndirectives;
  char *storage;
};

int swat3_fmt_parse_con(const char *text, size_t len, struct swat3_con_script *out,
                        size_t *error_line);
void swat3_fmt_free_con(struct swat3_con_script *script);

enum swat3_credit_kind { SWAT3_CREDIT_BLANK, SWAT3_CREDIT_HEADING, SWAT3_CREDIT_TEXT };

struct swat3_credit_line {
  enum swat3_credit_kind kind;
  const char *text;
};

struct swat3_credits {
  struct swat3_credit_line *lines; /* physical line = array index + 1 */
  size_t nlines;
  char *storage;
};

int swat3_fmt_parse_credits(const char *text, size_t len, struct swat3_credits *out,
                            size_t *error_line);
void swat3_fmt_free_credits(struct swat3_credits *credits);

struct swat3_bitmap_font {
  struct swat3_image image; /* top-down RGBA, transparent magenta and metric row */
  unsigned *marks; /* ordered x positions of the top-row metrics */
  size_t nmarks;
  unsigned space_advance;
  unsigned last_cell_w;
  uint16_t base_a0;
  uint16_t max_glyph_cell;
};

struct swat3_glyph_metric {
  unsigned x;       /* Atlas start column (y = 1, h = image.h - 1) */
  unsigned w;       /* Glyph slice width in pixels (0 for space/unmapped) */
  unsigned advance; /* Horizontal pen advance in pixels */
  uint8_t valid;    /* 1 if mapped in this font, 0 if unmapped control/missing */
};

int swat3_fmt_load_bitmap_font(const uint8_t *buf, size_t len, struct swat3_bitmap_font *out);
void swat3_fmt_free_bitmap_font(struct swat3_bitmap_font *font);
int swat3_bitmap_font_glyph(const struct swat3_bitmap_font *font,
                            uint8_t ch, struct swat3_glyph_metric *out);
unsigned swat3_bitmap_font_measure(const struct swat3_bitmap_font *font,
                                   const char *text);

#endif
