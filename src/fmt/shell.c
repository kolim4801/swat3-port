/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/shell.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct lines {
  char *next;
  size_t number;
};

static int horizontal(char c)
{
  return c == ' ' || c == '\t';
}

static char *skip_space(char *p)
{
  while (horizontal(*p)) p++;
  return p;
}

static char *trim_end(char *p)
{
  char *end = p + strlen(p);
  while (end > p && horizontal(end[-1])) end--;
  return end;
}

static int ascii_equal(const char *p, size_t len, const char *word)
{
  if (len != strlen(word)) return 0;
  for (size_t i = 0; i < len; i++) {
    unsigned char a = (unsigned char)p[i], b = (unsigned char)word[i];
    if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
    if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
    if (a != b) return 0;
  }
  return 1;
}

static char *copy_text(const char *text, size_t len)
{
  if (!text || len == SIZE_MAX || memchr(text, '\0', len)) return NULL;
  char *copy = malloc(len + 1);
  if (copy) {
    memcpy(copy, text, len);
    copy[len] = '\0';
  }
  return copy;
}

static char *next_line(struct lines *src)
{
  char *start = src->next;
  if (!*start) return NULL;
  char *end = start + strcspn(start, "\r\n");
  char *next = end;
  if (*next == '\r') next++;
  if (*next == '\n') next++;
  *end = '\0';
  src->next = next;
  src->number++;
  return start;
}

static void *reserve(void *items, size_t *cap, size_t used, size_t stride)
{
  if (used < *cap) return items;
  size_t limit = SIZE_MAX / stride;
  size_t next = *cap > limit / 2 ? limit : *cap ? 2 * *cap : 16;
  if (next <= used) return NULL;
  void *grown = realloc(items, next * stride);
  if (grown) *cap = next;
  return grown;
}

static char *without_comment(char *p)
{
  char *start = skip_space(p);
  for (p = start; *p; p++) {
    if (p[0] == '/' && p[1] == '/' && (p == start || horizontal(p[-1]))) {
      *p = '\0';
      break;
    }
  }
  *trim_end(start) = '\0';
  return start;
}

const char *swat3_shell_next_word(const char **cursor, size_t *len)
{
  const char *p = *cursor;
  while (horizontal(*p)) p++;
  const char *start = p;
  while (*p && !horizontal(*p)) p++;
  *cursor = p;
  *len = (size_t)(p - start);
  return *len ? start : NULL;
}

static char *take_word(char **rest)
{
  char *word = skip_space(*rest);
  char *end = word + strcspn(word, " \t");
  *rest = *end ? skip_space(end + 1) : end;
  *end = '\0';
  return end == word ? NULL : word;
}

void swat3_fmt_free_menu(struct swat3_menu_tree *tree)
{
  free(tree->blocks);
  free(tree->rows);
  free(tree->storage);
  *tree = (struct swat3_menu_tree){0};
}

int swat3_fmt_parse_menu(const char *text, size_t len, struct swat3_menu_tree *out,
                         size_t *error_line)
{
  if (error_line) *error_line = 0;
  if (!out) return -1;
  *out = (struct swat3_menu_tree){0};
  out->storage = copy_text(text, len);
  if (!out->storage) return -1;

  struct lines src = {out->storage, 0};
  size_t block_cap = 0, row_cap = 0, parent = SWAT3_SHELL_NO_INDEX;
  size_t pending_line = 0, bad_line = 0;
  char *pending = NULL, *line;
  while ((line = next_line(&src))) {
    line = without_comment(line);
    if (!*line) continue;
    bad_line = src.number;
    if (!strcmp(line, "{")) {
      if (!pending || strpbrk(pending, " \t{}") ||
          (parent == SWAT3_SHELL_NO_INDEX &&
           (out->nblocks || !ascii_equal(pending, strlen(pending), "MenuInfo"))))
        goto fail;
      struct swat3_menu_block *blocks = reserve(out->blocks, &block_cap, out->nblocks,
                                                sizeof(*blocks));
      if (!blocks) goto oom;
      out->blocks = blocks;
      blocks[out->nblocks] = (struct swat3_menu_block){
        .name = pending, .line = pending_line, .parent = parent, .first_row = out->nrows
      };
      parent = out->nblocks++;
      pending = NULL;
      continue;
    }
    if (pending) {
      if (parent == SWAT3_SHELL_NO_INDEX) {
        bad_line = pending_line;
        goto fail;
      }
      struct swat3_menu_row *rows = reserve(out->rows, &row_cap, out->nrows, sizeof(*rows));
      if (!rows) goto oom;
      out->rows = rows;
      rows[out->nrows++] = (struct swat3_menu_row){pending_line, parent, pending};
      out->blocks[parent].nrows++;
      pending = NULL;
    }
    if (!strcmp(line, "}")) {
      if (parent == SWAT3_SHELL_NO_INDEX) goto fail;
      struct swat3_menu_block *block = &out->blocks[parent];
      block->end_line = src.number;
      block->subtree_end = out->nblocks;
      block->end_row = out->nrows;
      parent = block->parent;
    } else {
      pending = line;
      pending_line = src.number;
    }
  }
  if (!out->nblocks || pending || parent != SWAT3_SHELL_NO_INDEX) {
    bad_line = pending ? pending_line : src.number + 1;
    goto fail;
  }
  return 0;

oom:
  bad_line = 0;
fail:
  swat3_fmt_free_menu(out);
  if (error_line) *error_line = bad_line;
  return -1;
}

void swat3_fmt_free_shell_strings(struct swat3_shell_strings *strings)
{
  free(strings->entries);
  free(strings->storage);
  *strings = (struct swat3_shell_strings){0};
}

int swat3_fmt_parse_shell_strings(const char *text, size_t len,
                                  struct swat3_shell_strings *out, size_t *error_line)
{
  if (error_line) *error_line = 0;
  if (!out) return -1;
  *out = (struct swat3_shell_strings){0};
  out->storage = copy_text(text, len);
  if (!out->storage) return -1;

  struct lines src = {out->storage, 0};
  size_t cap = 0, bad_line = 0;
  enum { NEED_HEADER, NEED_BRACE, IN_TABLE, DONE } state = NEED_HEADER;
  char *line;
  while ((line = next_line(&src))) {
    line = without_comment(line);
    if (!*line) continue;
    bad_line = src.number;
    if (state == NEED_HEADER && ascii_equal(line, strlen(line), "Strings")) {
      state = NEED_BRACE;
    } else if (state == NEED_BRACE && !strcmp(line, "{")) {
      state = IN_TABLE;
    } else if (state == IN_TABLE && !strcmp(line, "}")) {
      state = DONE;
    } else if (state == IN_TABLE) {
      struct swat3_shell_string entry = {.line = src.number, .end_line = src.number};
      if (*line == '[') {
        size_t length = strlen(line);
        if (length < 3 || line[length - 1] != ']' || ascii_equal(line, length, "[End]"))
          goto fail;
        line[length - 1] = '\0';
        entry.key = line + 1;
        char *value = src.next;
        char *write = value;
        int has_line = 0;
        while ((line = next_line(&src))) {
          char *start = skip_space(line);
          if (ascii_equal(start, (size_t)(trim_end(start) - start), "[End]"))
            break;
          if (has_line) *write++ = '\n';
          size_t bytes = strlen(line);
          memmove(write, line, bytes);
          write += bytes;
          has_line = 1;
        }
        if (!line) goto fail;
        *write = '\0';
        entry.value = value;
        entry.end_line = src.number;
      } else {
        entry.key = take_word(&line);
        entry.value = line;
      }
      struct swat3_shell_string *entries = reserve(out->entries, &cap, out->nentries,
                                                   sizeof(*entries));
      if (!entries) {
        bad_line = 0;
        goto fail;
      }
      out->entries = entries;
      entries[out->nentries++] = entry;
    } else {
      goto fail;
    }
  }
  if (state == DONE) return 0;
  bad_line = src.number + 1;

fail:
  swat3_fmt_free_shell_strings(out);
  if (error_line) *error_line = bad_line;
  return -1;
}

const struct swat3_shell_string *swat3_shell_find_string(
    const struct swat3_shell_strings *strings, const char *key)
{
  if (!strings || !key) return NULL;
  size_t len = strlen(key);
  for (size_t i = 0; i < strings->nentries; i++) {
    if (ascii_equal(key, len, strings->entries[i].key)) return &strings->entries[i];
  }
  return NULL;
}

const char *swat3_shell_resolve_string(const struct swat3_shell_strings *strings,
                                        const char *key, char *scratch, size_t size)
{
  const struct swat3_shell_string *entry = swat3_shell_find_string(strings, key);
  if (entry) return entry->value;
  if (!key || !scratch || !size) return NULL;
  int count = snprintf(scratch, size, "%s not found", key);
  return count >= 0 && (size_t)count < size ? scratch : NULL;
}

void swat3_fmt_free_con(struct swat3_con_script *script)
{
  free(script->directives);
  free(script->storage);
  *script = (struct swat3_con_script){0};
}

static char *quoted_payload(char *p)
{
  if (*p != '"') return NULL;
  char *end = strchr(++p, '"');
  if (!end) return NULL;
  char *tail = skip_space(end + 1);
  if (*tail == ';') tail = skip_space(tail + 1);
  if (*tail && *tail != '#' && strncmp(tail, "//", 2)) return NULL;
  *end = '\0';
  return p;
}

static int con_directive(char *p, struct swat3_con_directive *d)
{
  d->opcode = take_word(&p);
  size_t len = strlen(d->opcode);
  if (ascii_equal(d->opcode, len, "prompt")) {
    d->kind = SWAT3_CON_PROMPT;
    d->arg = take_word(&p);
    d->id = take_word(&p);
    if (!d->id || !*p) return -1;
  } else if (ascii_equal(d->opcode, len, "promptctrl")) {
    d->kind = SWAT3_CON_CONTROL;
    p = quoted_payload(p);
    if (!p) return -1;
    d->arg = take_word(&p);
    if (!d->arg || !*p) return -1;
  } else if (ascii_equal(d->opcode, len, "mapkey")) {
    d->kind = SWAT3_CON_MAPKEY;
    d->arg = take_word(&p);
    if (!d->arg || !strchr("+-", d->arg[0]) || !d->arg[1]) return -1;
    p = quoted_payload(p);
    if (!p) return -1;
  } else if (ascii_equal(d->opcode, len, "run")) {
    d->kind = SWAT3_CON_RUN;
    d->arg = take_word(&p);
    if (!d->arg) return -1;
  } else {
    d->kind = SWAT3_CON_OTHER;
  }
  d->value = p;
  return 0;
}

int swat3_fmt_parse_con(const char *text, size_t len, struct swat3_con_script *out,
                        size_t *error_line)
{
  if (error_line) *error_line = 0;
  if (!out) return -1;
  *out = (struct swat3_con_script){0};
  out->storage = copy_text(text, len);
  if (!out->storage) return -1;

  struct lines src = {out->storage, 0};
  size_t cap = 0;
  char *line;
  while ((line = next_line(&src))) {
    line = skip_space(line);
    *trim_end(line) = '\0';
    if (!*line || *line == '#' || !strncmp(line, "//", 2)) continue;
    struct swat3_con_directive d = {.line = src.number};
    if (con_directive(line, &d)) {
      if (error_line) *error_line = src.number;
      swat3_fmt_free_con(out);
      return -1;
    }
    struct swat3_con_directive *directives = reserve(out->directives, &cap, out->ndirectives,
                                                     sizeof(*directives));
    if (!directives) {
      swat3_fmt_free_con(out);
      return -1;
    }
    out->directives = directives;
    directives[out->ndirectives++] = d;
  }
  return 0;
}

void swat3_fmt_free_credits(struct swat3_credits *credits)
{
  free(credits->lines);
  free(credits->storage);
  *credits = (struct swat3_credits){0};
}

int swat3_fmt_parse_credits(const char *text, size_t len, struct swat3_credits *out,
                            size_t *error_line)
{
  if (error_line) *error_line = 0;
  if (!out) return -1;
  *out = (struct swat3_credits){0};
  out->storage = copy_text(text, len);
  if (!out->storage) return -1;

  struct lines src = {out->storage, 0};
  size_t cap = 0;
  char *line;
  while ((line = next_line(&src))) {
    line = skip_space(line);
    *trim_end(line) = '\0';
    struct swat3_credit_line credit = {SWAT3_CREDIT_TEXT, line};
    if (!*line) credit.kind = SWAT3_CREDIT_BLANK;
    else if (*line == '[') {
      credit.kind = SWAT3_CREDIT_HEADING;
      credit.text = skip_space(line + 1);
      if (!*credit.text) {
        if (error_line) *error_line = src.number;
        swat3_fmt_free_credits(out);
        return -1;
      }
    }
    struct swat3_credit_line *items = reserve(out->lines, &cap, out->nlines, sizeof(*items));
    if (!items) {
      swat3_fmt_free_credits(out);
      return -1;
    }
    out->lines = items;
    items[out->nlines++] = credit;
  }
  return 0;
}

void swat3_fmt_free_bitmap_font(struct swat3_bitmap_font *font)
{
  swat3_fmt_free_image(&font->image);
  free(font->marks);
  *font = (struct swat3_bitmap_font){0};
}

static int font_mark(uint32_t pixel)
{
  /* One ESTAB atlas has four black pixels beyond the metrics. */
  return (pixel & 0xffu) && (pixel >> 8);
}

static int font_cell_has_ink(const struct swat3_bitmap_font *font, size_t cell)
{
  if (!font || cell >= font->nmarks)
    return 0;
  const unsigned x0 = font->marks[cell];
  const unsigned x1 = (cell + 1u < font->nmarks) ? font->marks[cell + 1u] : font->image.w;
  for (unsigned y = 1; y < font->image.h; y++) {
    const uint32_t *row = font->image.px + (size_t)y * font->image.w;
    for (unsigned x = x0; x < x1 && x < font->image.w; x++) {
      if (row[x] & 0xffu)
        return 1;
    }
  }
  return 0;
}

static unsigned font_cell_width(const struct swat3_bitmap_font *font, size_t cell)
{
  if (!font || cell >= font->nmarks)
    return 0;
  if (cell + 1u < font->nmarks)
    return font->marks[cell + 1u] - font->marks[cell];
  return font->last_cell_w;
}

int swat3_fmt_load_bitmap_font(const uint8_t *buf, size_t len, struct swat3_bitmap_font *out)
{
  if (!out) return -1;
  *out = (struct swat3_bitmap_font){0};
  if (swat3_fmt_load_bmp(buf, len, 1, &out->image)) return -1;

  struct swat3_image *image = &out->image;
  size_t nmarks = 0;
  for (unsigned x = 0; x < image->w; x++) nmarks += font_mark(image->px[x]);
  if (image->h < 2 || !nmarks || nmarks > SIZE_MAX / sizeof(*out->marks))
    goto fail;
  out->marks = malloc(nmarks * sizeof(*out->marks));
  if (!out->marks) goto fail;
  for (unsigned x = 0; x < image->w; x++) {
    if (font_mark(image->px[x])) out->marks[out->nmarks++] = x;
    image->px[x] &= 0xffffff00u;
  }

  /* Trim trailing BMP buffer padding on the final glyph cell by ink extent. */
  const unsigned last_start = out->marks[out->nmarks - 1u];
  unsigned max_ink_x = last_start;
  int found_tail_ink = 0;
  for (unsigned y = 1; y < image->h; y++) {
    const uint32_t *row = image->px + (size_t)y * image->w;
    for (unsigned x = last_start; x < image->w; x++) {
      if ((row[x] & 0xffu) && (!found_tail_ink || x > max_ink_x)) {
        max_ink_x = x;
        found_tail_ink = 1;
      }
    }
  }
  if (found_tail_ink) {
    unsigned trimmed = (max_ink_x - last_start) + 2u;
    if (last_start + trimmed > image->w)
      trimmed = image->w - last_start;
    out->last_cell_w = trimmed;
  } else {
    out->last_cell_w = image->w > last_start ? image->w - last_start : 0u;
  }

  /* Compute Space advance: narrow separator faces derive half-'A' width. */
  if (out->nmarks > 1u) {
    unsigned spw = out->marks[1] - out->marks[0];
    if (spw < 4u && out->nmarks > 34u) {
      unsigned aw = out->marks[34] - out->marks[33];
      unsigned half = (aw + 1u) / 2u;
      out->space_advance = half >= 4u ? half : 4u;
    } else {
      out->space_advance = spw;
    }
  } else {
    out->space_advance = 4u;
  }

  /* Align 0xA0..0xFF across 220..227-mark color variants. */
  if (out->nmarks >= 200u) {
    if (out->nmarks == 227u) {
      out->base_a0 = 128u;
      out->max_glyph_cell = 223u;
    } else {
      size_t anchor = 0;
      for (size_t k = 126u; k <= 131u && k < out->nmarks; k++) {
        if (!font_cell_has_ink(out, k)) {
          anchor = k;
          break;
        }
      }
      if (!anchor)
        anchor = out->nmarks > 94u ? out->nmarks - 94u : 127u;
      out->base_a0 = (uint16_t)anchor;
      out->max_glyph_cell = (uint16_t)(out->nmarks - 1u);
    }
  } else {
    out->max_glyph_cell = (uint16_t)(out->nmarks - 1u);
  }
  return 0;

fail:
  swat3_fmt_free_bitmap_font(out);
  return -1;
}

int swat3_bitmap_font_glyph(const struct swat3_bitmap_font *font,
                            uint8_t ch, struct swat3_glyph_metric *out)
{
  if (!out)
    return -1;
  *out = (struct swat3_glyph_metric){0};
  if (!font || !font->marks || font->nmarks == 0u)
    return -1;

  if (font->nmarks < 200u) {
    if (ch < 32u || (size_t)(ch - 32u) >= font->nmarks)
      return -1;
    size_t k = (size_t)(ch - 32u);
    out->x = font->marks[k];
    out->w = font_cell_width(font, k);
    out->advance = (k == 0u) ? font->space_advance : out->w;
    out->valid = 1u;
    return 0;
  }

  if (ch < 0x20u)
    return -1;
  if (ch == 0x20u) {
    out->x = font->marks[0];
    out->w = 0u;
    out->advance = font->space_advance;
    out->valid = 1u;
    return 0;
  }
  if (ch <= 0x7Eu) {
    size_t k = (size_t)(ch - 32u);
    if (k >= font->nmarks)
      return -1;
    out->x = font->marks[k];
    out->w = font_cell_width(font, k);
    out->advance = out->w;
    out->valid = 1u;
    return 0;
  }
  if (ch == 0x7Fu || ch == 0x81u || ch == 0x8Du || ch == 0x8Fu ||
      ch == 0x90u || ch == 0x9Du)
    return -1;
  if (ch < 0xA0u) {
    /* Map defined CP1252 slots sequentially into [95 .. base_a0 - 1]. */
    static const uint8_t cp_idx[32] = {
      0, 255, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 255, 12, 255,
      255, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 255, 25, 26
    };
    uint8_t slot = cp_idx[ch - 0x80u];
    if (slot == 255u)
      return -1;
    size_t k = 95u + (size_t)slot;
    if (k >= font->base_a0 || k >= font->nmarks)
      return -1;
    out->x = font->marks[k];
    out->w = font_cell_width(font, k);
    out->advance = out->w;
    out->valid = 1u;
    return 0;
  }
  if (ch == 0xA0u) {
    size_t k = font->base_a0 < font->nmarks ? (size_t)font->base_a0 : 0u;
    out->x = font->marks[k];
    out->w = 0u;
    out->advance = font->space_advance;
    out->valid = 1u;
    return 0;
  }

  size_t k = (size_t)font->base_a0 + (size_t)(ch - 0xA0u);
  if (k > (size_t)font->max_glyph_cell || k >= font->nmarks)
    return -1;
  out->x = font->marks[k];
  out->w = font_cell_width(font, k);
  out->advance = out->w;
  out->valid = 1u;
  return 0;
}

unsigned swat3_bitmap_font_measure(const struct swat3_bitmap_font *font,
                                   const char *text)
{
  if (!font || !text)
    return 0u;
  unsigned total = 0u;
  for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
    struct swat3_glyph_metric m;
    if (swat3_bitmap_font_glyph(font, *p, &m) == 0 && m.valid)
      total += m.advance;
    else
      total += font->space_advance ? font->space_advance : 4u;
  }
  return total;
}
