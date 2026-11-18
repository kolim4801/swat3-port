/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/mission.h"

#include <stdlib.h>
#include <string.h>

struct span { const char *begin, *end; };

struct reader {
  struct span input;
  size_t line;
  char *storage;
  size_t available;
  int oom;
};

static int horizontal(char c)
{
  return c == ' ' || c == '\t';
}

static struct span trim(struct span s)
{
  while (s.begin < s.end && horizontal(*s.begin))
    s.begin++;
  while (s.end > s.begin && horizontal(s.end[-1]))
    s.end--;
  return s;
}

static struct span next_line(struct reader *r)
{
  struct span s = { r->input.begin, r->input.begin };
  while (s.end < r->input.end && *s.end != '\r' && *s.end != '\n')
    s.end++;
  r->input.begin = s.end;
  if (r->input.begin < r->input.end && *r->input.begin == '\r')
    r->input.begin++;
  if (r->input.begin < r->input.end && *r->input.begin == '\n')
    r->input.begin++;
  r->line++;
  return s;
}

static int span_eq(struct span s, const char *word)
{
  for (; s.begin < s.end && *word; s.begin++, word++) {
    unsigned char a = (unsigned char)*s.begin, b = (unsigned char)*word;
    if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
    if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
    if (a != b) return 0;
  }
  return s.begin == s.end && !*word;
}

static struct span uncomment(struct span s)
{
  int quoted = 0;
  for (const char *p = s.begin; s.end - p >= 2; p++) {
    if (*p == '"')
      quoted = !quoted;
    if (!quoted && p[0] == '/' && p[1] == '/') {
      s.end = p;
      break;
    }
  }
  return trim(s);
}

/* A grouped field must end at a delimiter. Words and prose are byte strings. */
static struct span take(struct span *s)
{
  *s = trim(*s);
  struct span field = { s->begin, s->begin };
  if (s->begin == s->end)
    return field;

  char open = *s->begin;
  char close = open == '(' ? ')' : open == '[' ? ']' : open == '"' ? '"' : 0;
  const char *p = s->begin;
  if (close) {
    size_t depth = 1;
    int quoted = 0;
    while (++p < s->end) {
      if (open != '"' && *p == '"') {
        quoted = !quoted;
        continue;
      }
      if (quoted) continue;
      if (*p == close) {
        if (--depth == 0) break;
      } else if (*p == open) {
        depth++;
      }
    }
    if (p == s->end || (++p < s->end && !horizontal(*p)))
      return field;
  } else {
    size_t depth = 0;
    int quoted = 0;
    for (; p < s->end; p++) {
      if (!depth && horizontal(*p)) break;
      if (*p == '"' && depth) quoted = !quoted;
      if (quoted) continue;
      if (*p == '(') depth++;
      if (*p == ')') {
        if (!depth) return field;
        depth--;
      }
    }
    if (depth) return field;
  }
  field.end = p;
  s->begin = p;
  return field;
}

static int unsigned_field(struct span s, uint32_t *out)
{
  uint32_t n = 0;
  if (s.begin == s.end) return -1;
  for (; s.begin < s.end; s.begin++) {
    if (*s.begin < '0' || *s.begin > '9') return -1;
    unsigned d = (unsigned)(*s.begin - '0');
    if (n > (UINT32_MAX - d) / 10u) return -1;
    n = 10u * n + d;
  }
  *out = n;
  return 0;
}

static const char *store(struct reader *r, struct span s)
{
  size_t n = (size_t)(s.end - s.begin);
  if (n >= r->available)
    return NULL;
  char *stored = r->storage;
  memcpy(stored, s.begin, n);
  stored[n] = '\0';
  r->storage += n + 1;
  r->available -= n + 1;
  return stored;
}

static void *grow(struct reader *r, void *items, size_t *cap, size_t used, size_t size)
{
  if (used < *cap) return items;
  size_t limit = SIZE_MAX / size;
  size_t n = *cap > limit / 2 ? limit : *cap ? 2 * *cap : 16;
  void *next = n > used ? realloc(items, n * size) : NULL;
  if (!next) r->oom = 1;
  else *cap = n;
  return next;
}

struct mission_reader {
  struct reader reader;
  struct swat3_mission_text *doc;
  size_t block_cap, row_cap, field_cap, block;
};

static int add_field(struct mission_reader *r, struct span field)
{
  struct swat3_mission_text *doc = r->doc;
  const char **fields = grow(&r->reader, doc->fields, &r->field_cap,
                            doc->nfields, sizeof *fields);
  if (!fields) return -1;
  doc->fields = fields;
  const char *value = store(&r->reader, field);
  if (!value) return -1;
  fields[doc->nfields++] = value;
  return 0;
}

static int add_row(struct mission_reader *r, size_t first, size_t line)
{
  struct swat3_mission_text *doc = r->doc;
  struct swat3_mission_row *rows = grow(&r->reader, doc->rows, &r->row_cap,
                                      doc->nrows, sizeof *rows);
  if (!rows) return -1;
  doc->rows = rows;
  rows[doc->nrows++] = (struct swat3_mission_row){ line, first, doc->nfields - first };
  doc->blocks[r->block].nrows++;
  return 0;
}

/* Field layouts: s = token, u = unsigned, p = percent, b = bit,
 * [ and ( = grouped token, r = the entire rest of the line. */
static int fields(struct mission_reader *r, struct span *line, const char *layout)
{
  for (; *layout; layout++) {
    struct span f = *layout == 'r' ? trim(*line) : take(line);
    if (f.begin == f.end) return -1;
    if (*layout == 'r') line->begin = line->end;
    if ((*layout == '[' || *layout == '(') && *f.begin != *layout)
      return -1;
    if (*layout == 'u' || *layout == 'p' || *layout == 'b') {
      uint32_t value;
      if (unsigned_field(f, &value) || (*layout == 'p' && value > 100) ||
          (*layout == 'b' && value > 1))
        return -1;
    }
    if (add_field(r, f)) return -1;
  }
  return 0;
}

static int tail(struct mission_reader *r, struct span line)
{
  line = trim(line);
  while (line.begin < line.end)
    if (fields(r, &line, "s")) return -1;
  return 0;
}

static int roster_prefix(struct span line)
{
  struct span id = take(&line);
  if (id.begin == id.end) return 0;
  for (int i = 0; i < 5; i++) {
    uint32_t value;
    if (unsigned_field(take(&line), &value)) return 0;
  }
  for (int i = 0; i < 2; i++) {
    struct span f = take(&line);
    if (f.begin == f.end) return 0;
  }
  return trim(line).begin < line.end;
}

static int roster_rows(struct mission_reader *r, struct span line, int overlay)
{
  while (line.begin < line.end) {
    size_t first = r->doc->nfields;
    if (fields(r, &line, "suuuuuss")) return -1;
    line = trim(line);
    struct span display = line;
    for (const char *p = line.begin; overlay && p < line.end;) {
      while (p < line.end && !horizontal(*p)) p++;
      const char *gap = p;
      while (p < line.end && horizontal(*p)) p++;
      if (p < line.end && (p - gap > 1 || *gap == '\t') &&
          roster_prefix((struct span){ p, line.end })) {
        display.end = gap;
        break;
      }
    }
    if ((overlay || display.begin < display.end) && fields(r, &display, "r"))
      return -1;
    if (add_row(r, first, r->reader.line)) return -1;
    if (!overlay) return 0;
    line.begin = display.end;
    line = trim(line);
  }
  return 0;
}

static int description(struct mission_reader *r, struct span marker, size_t first)
{
  size_t line = r->reader.line;
  struct span body = { r->reader.input.begin, r->reader.input.begin };
  while (r->reader.input.begin < r->reader.input.end) {
    struct span raw = next_line(&r->reader);
    if (span_eq(trim(raw), "[End]")) {
      if (add_field(r, marker) || add_field(r, body)) return -1;
      return add_row(r, first, line);
    }
    body.end = raw.end;
  }
  return -1;
}

static int chat_fields(struct mission_reader *r, struct span line)
{
  for (int i = 0; i < 6; i++) {
    const char *tab = memchr(line.begin, '\t', (size_t)(line.end - line.begin));
    if ((i < 5) != (tab != NULL)) return -1;
    struct span f = trim((struct span){ line.begin, tab ? tab : line.end });
    uint32_t value;
    if ((i < 2 || i == 5) && unsigned_field(f, &value)) return -1;
    if (add_field(r, f)) return -1;
    if (tab) line.begin = tab + 1;
  }
  return 0;
}

static int table_row(struct mission_reader *r, struct span line,
                     enum swat3_mission_section section, size_t first)
{
  const char *layout;
  switch (section) {
  case SWAT3_SECTION_GUNS: layout = "sssssssss((ssss(ssssssssss"; break;
  case SWAT3_SECTION_AMMO_DEFS: layout = "sssbbbssr"; break;
  case SWAT3_SECTION_AMMO_BODY: layout = "s((((((((((((((((((((("; break;
  case SWAT3_SECTION_AMMO_MATERIALS: layout = "s(((((((((((("; break;
  case SWAT3_SECTION_ITEMS: layout = "sbssssssssu"; break;
  case SWAT3_SECTION_TRANSITIONS: layout = "sss"; break;
  case SWAT3_SECTION_ANIMATIONS: layout = "ssssu(ssss("; break;
  case SWAT3_SECTION_ARMOR_BODY: layout = "sussssss"; break;
  case SWAT3_SECTION_OFFICERS: layout = "usuuss("; break;
  case SWAT3_SECTION_ENTITIES: layout = "ss("; break;
  case SWAT3_SECTION_SOUND_ENVIRONMENTS: layout = "suuus"; break;
  case SWAT3_SECTION_SOUNDS: layout = "ssussbssb"; break;
  case SWAT3_SECTION_CAMOS: layout = "sbss"; break;
  case SWAT3_SECTION_CAMO_TEXTURES: layout = "ssss"; break;
  case SWAT3_SECTION_BUTTONS: layout = "ssssu"; break;
  case SWAT3_SECTION_INDICATORS: layout = "ssuussuuusssu"; break;
  case SWAT3_SECTION_MP_MODELS: layout = "sbs"; break;
  case SWAT3_SECTION_MP_MODEL_ARMOR: layout = "sss"; break;
  case SWAT3_SECTION_INVENTORY_ITEMS:
  case SWAT3_SECTION_STATE_TABLE:
  case SWAT3_SECTION_MENU:
  case SWAT3_SECTION_SCRIPT: {
    if (tail(r, line)) return -1;
    const struct swat3_mission_text *doc = r->doc;
    size_t n = doc->nfields - first;
    if (section == SWAT3_SECTION_INVENTORY_ITEMS) return n == 12 || n == 13 ? 0 : -1;
    if (section == SWAT3_SECTION_STATE_TABLE) return n == 3 || n == 4 ? 0 : -1;
    if (section == SWAT3_SECTION_MENU) return n == 14 || n == 15 ? 0 : -1;
    struct span cmd = take(&line);
    if (span_eq(cmd, "Stop")) return n == 1 ? 0 : -1;
    if (span_eq(cmd, "Sleep")) return n == 2 ? 0 : -1;
    if (span_eq(cmd, "Cmd") && (n == 3 || n == 5)) {
      if (n == 3) return 0;
      const char *wait = doc->fields[first + 3];
      return span_eq((struct span){ wait, wait + strlen(wait) }, "wait") ? 0 : -1;
    }
    return -1;
  }
  case SWAT3_SECTION_CUSTOM_CHAT: return chat_fields(r, line);
  default: return -1;
  }
  return fields(r, &line, layout) || trim(line).begin < line.end ? -1 : 0;
}

static int mission_row(struct mission_reader *r, struct span line,
                       enum swat3_mission_format format)
{
  enum swat3_mission_section section = r->doc->blocks[r->block].section;
  size_t first = r->doc->nfields;
  const char *layout;
  switch (section) {
  case SWAT3_SECTION_INFO:
    if (span_eq(line, "[FullDesc]"))
      return description(r, line, first);
    layout = "sr";
    break;
  case SWAT3_SECTION_STRINGS:
    if (format == SWAT3_OFFICERS && *line.begin == '[') {
      struct span key = take(&line);
      if (key.begin == key.end || trim(line).begin < line.end || span_eq(key, "[End]"))
        return -1;
      return description(r, key, first);
    }
    layout = "sr";
    break;
  case SWAT3_SECTION_OBJECTIVES:
    if (fields(r, &line, "ssu")) return -1;
    layout = trim(line).begin < line.end ? "s" : "";
    break;
  case SWAT3_SECTION_SWAT_START:
  case SWAT3_SECTION_TERR_START: {
    const char *tab = memchr(line.begin, '\t', (size_t)(line.end - line.begin));
    if (!tab || add_field(r, trim((struct span){ line.begin, tab }))) return -1;
    line.begin = tab;
    if (fields(r, &line, "s") || tail(r, line)) return -1;
    return add_row(r, first, r->reader.line);
  }
  case SWAT3_SECTION_CHARACTERS:
    if (format == SWAT3_MISSION_CHARACTERS || format == SWAT3_GLOBAL_CHARACTERS)
      return roster_rows(r, line, format == SWAT3_MISSION_CHARACTERS);
    if (fields(r, &line, "ss[sspsppbbbbbbbbbs") || tail(r, line)) return -1;
    return add_row(r, first, r->reader.line);
  case SWAT3_SECTION_ENTRYPOINTS: layout = "ur"; break;
  case SWAT3_SECTION_MAP_LOAD_DATA: layout = "subssss("; break;
  case SWAT3_SECTION_MAPS: layout = "su((((((bss"; break;
  case SWAT3_SECTION_EXCLUDE_MISSION: layout = "ssss"; break;
  case SWAT3_SECTION_VALOR_EVENTS: layout = "sssu"; break;
  case SWAT3_SECTION_EFFECTS: layout = "ss("; break;
  case SWAT3_SECTION_SKINS:
    if (format == SWAT3_GLOBAL_SKINS) {
      if (fields(r, &line, "sss")) return -1;
      if (trim(line).begin == line.end) return add_row(r, first, r->reader.line);
      if (fields(r, &line, "sb")) return -1;
    } else if (fields(r, &line, "ssssb")) {
      return -1;
    }
    layout = trim(line).begin < line.end ? "uuuuuuuuuu" : "";
    break;
  case SWAT3_SECTION_SPRITES:
    if (fields(r, &line, "ssussbsssus")) return -1;
    layout = trim(line).begin < line.end ? "s" : "";
    break;
  default:
    if (table_row(r, line, section, first)) return -1;
    return add_row(r, first, r->reader.line);
  }
  if (fields(r, &line, layout) || trim(line).begin < line.end)
    return -1;
  return add_row(r, first, r->reader.line);
}

static int section_kind(enum swat3_mission_format format, struct span name,
                        size_t parent, enum swat3_mission_section *out)
{
  static const struct {
    const char *name;
    enum swat3_mission_format format;
    enum swat3_mission_section section;
    int nested;
  } sections[] = {
    { "Mission_Info", SWAT3_MISSION_SSE, SWAT3_SECTION_INFO, 0 },
    { "Objectives", SWAT3_MISSION_SSE, SWAT3_SECTION_OBJECTIVES, 0 },
    { "SWAT_Start", SWAT3_MISSION_SSE, SWAT3_SECTION_SWAT_START, 0 },
    { "Terr_Start", SWAT3_MISSION_SSE, SWAT3_SECTION_TERR_START, 0 },
    { "Characters", SWAT3_MISSION_SSE, SWAT3_SECTION_CHARACTERS, 0 },
    { "Mission_Info", SWAT3_MISSION_INFO, SWAT3_SECTION_INFO, 1 },
    { "Entrypoints", SWAT3_MISSION_INFO, SWAT3_SECTION_ENTRYPOINTS, 1 },
    { "MapLoadData", SWAT3_MISSION_INFO, SWAT3_SECTION_MAP_LOAD_DATA, 1 },
    { "Maps", SWAT3_MISSION_INFO, SWAT3_SECTION_MAPS, 1 },
    { "Objectives", SWAT3_MISSION_OBJECTIVES, SWAT3_SECTION_OBJECTIVES, 0 },
    { "Strings", SWAT3_MISSION_OBJECTIVES, SWAT3_SECTION_STRINGS, 0 },
    { "ValorEvents", SWAT3_MISSION_OBJECTIVES, SWAT3_SECTION_VALOR_EVENTS, 0 },
    { "Strings", SWAT3_GLOBAL_OBJECTIVES, SWAT3_SECTION_STRINGS, 0 },
    { "ExcludeMission", SWAT3_GLOBAL_OBJECTIVES, SWAT3_SECTION_EXCLUDE_MISSION, 0 },
    { "ValorEvents", SWAT3_GLOBAL_OBJECTIVES, SWAT3_SECTION_VALOR_EVENTS, 0 },
    { "Characters", SWAT3_MISSION_CHARACTERS, SWAT3_SECTION_CHARACTERS, 0 },
    { "Skins", SWAT3_MISSION_SKINS, SWAT3_SECTION_SKINS, 0 },
    { "Effects", SWAT3_MISSION_EFFECTS, SWAT3_SECTION_EFFECTS, 0 },
    { "Sprites", SWAT3_MISSION_SPRITES, SWAT3_SECTION_SPRITES, 0 },
    { "Characters", SWAT3_GLOBAL_CHARACTERS, SWAT3_SECTION_CHARACTERS, 0 },
    { "Skins", SWAT3_GLOBAL_SKINS, SWAT3_SECTION_SKINS, 0 },
    { "Guns", SWAT3_GUNS, SWAT3_SECTION_GUNS, 0 },
    { "AmmoDefs", SWAT3_AMMO, SWAT3_SECTION_AMMO_DEFS, 0 },
    { "AmmoVsBody", SWAT3_AMMO, SWAT3_SECTION_AMMO_BODY, 0 },
    { "AmmoVsMaterials", SWAT3_AMMO, SWAT3_SECTION_AMMO_MATERIALS, 0 },
    { "Items", SWAT3_ITEMS, SWAT3_SECTION_ITEMS, 0 },
    { "Transitions", SWAT3_CLASS_DATA, SWAT3_SECTION_TRANSITIONS, 0 },
    { "InventoryItems", SWAT3_CLASS_DATA, SWAT3_SECTION_INVENTORY_ITEMS, 0 },
    { "Animations", SWAT3_CLASS_DATA, SWAT3_SECTION_ANIMATIONS, 0 },
    { "StateTable", SWAT3_CLASS_DATA, SWAT3_SECTION_STATE_TABLE, 0 },
    { "ArmorVsBody", SWAT3_CLASS_ARMOR, SWAT3_SECTION_ARMOR_BODY, 0 },
    { "Officers", SWAT3_OFFICERS, SWAT3_SECTION_OFFICERS, 0 },
    { "Strings", SWAT3_OFFICERS, SWAT3_SECTION_STRINGS, 0 },
    { "Strings", SWAT3_CONFIG, SWAT3_SECTION_STRINGS, 0 },
    { "Entities", SWAT3_ENTITY_TEMPLATES, SWAT3_SECTION_ENTITIES, 0 },
    { "SoundEnvironments", SWAT3_SOUNDS, SWAT3_SECTION_SOUND_ENVIRONMENTS, 0 },
    { "Sounds", SWAT3_SOUNDS, SWAT3_SECTION_SOUNDS, 0 },
    { "Script", SWAT3_MOVE_SCRIPT, SWAT3_SECTION_SCRIPT, 0 },
    { "Camos", SWAT3_CAMO, SWAT3_SECTION_CAMOS, 0 },
    { "CamoTexOverrides", SWAT3_CAMO, SWAT3_SECTION_CAMO_TEXTURES, 0 },
    { "Buttons", SWAT3_TACTICAL_UI, SWAT3_SECTION_BUTTONS, 0 },
    { "Indicators", SWAT3_TACTICAL_UI, SWAT3_SECTION_INDICATORS, 0 },
    { "Menu", SWAT3_TACTICAL_UI, SWAT3_SECTION_MENU, 0 },
    { "MPModels", SWAT3_MP_MODELS, SWAT3_SECTION_MP_MODELS, 0 },
    { "MPModelArmor", SWAT3_MP_MODELS, SWAT3_SECTION_MP_MODEL_ARMOR, 0 },
    { "CustomChat", SWAT3_CUSTOM_CHAT, SWAT3_SECTION_CUSTOM_CHAT, 0 }
  };

  int nested = parent != SWAT3_MISSION_NO_INDEX;
  for (size_t i = 0; i < sizeof sections / sizeof sections[0]; i++) {
    if (sections[i].format == format && sections[i].nested == nested &&
        span_eq(name, sections[i].name)) {
      *out = sections[i].section;
      return 0;
    }
  }
  if (!nested && format == SWAT3_MISSION_INFO) {
    *out = SWAT3_SECTION_MAP;
    return 0;
  }
  if (!nested && format == SWAT3_GLOBAL_OBJECTIVES && name.end - name.begin > 11 &&
      span_eq((struct span){ name.begin, name.begin + 11 }, "Objectives_")) {
    *out = SWAT3_SECTION_OBJECTIVES;
    return 0;
  }
  return -1;
}

static int open_block(struct mission_reader *r, enum swat3_mission_format format,
                      struct span header)
{
  struct swat3_mission_text *doc = r->doc;
  enum swat3_mission_section section;
  if (section_kind(format, header, r->block, &section)) return -1;
  struct swat3_mission_block *blocks = grow(&r->reader, doc->blocks, &r->block_cap,
                                           doc->nblocks, sizeof *blocks);
  if (!blocks) return -1;
  doc->blocks = blocks;
  const char *name = format == SWAT3_CUSTOM_CHAT ? "CustomChat" : store(&r->reader, header);
  if (!name) return -1;
  blocks[doc->nblocks] = (struct swat3_mission_block){
    name, section, r->block, doc->nrows, 0
  };
  r->block = doc->nblocks++;
  return 0;
}

static int init_reader(struct reader *r, const char *text, size_t len, char **storage)
{
  if (!text || len >= PTRDIFF_MAX || memchr(text, 0, len)) return -1;
  *storage = malloc(len + 1);
  if (!*storage) return -1;
  *r = (struct reader){ { text, text + len }, 0, *storage, len + 1, 0 };
  return 0;
}

static int opening_line(struct span line, struct span name, enum swat3_mission_format format)
{
  if (*line.begin != '{') return 0;
  line.begin++;
  line = trim(line);
  if (line.begin == line.end) return 1;
  if (format != SWAT3_TACTICAL_UI || !span_eq(name, "Menu")) return 0;
  struct span next = take(&line);
  return (span_eq(next, "Next") || span_eq(next, "Nxt")) &&
         span_eq(take(&line), "Current") && span_eq(take(&line), "Sent") &&
         span_eq(take(&line), "New") && trim(line).begin == line.end;
}

int swat3_fmt_parse_mission_text(const char *text, size_t len,
                                enum swat3_mission_format format,
                                struct swat3_mission_text *out, size_t *error_line)
{
  if (error_line) *error_line = 0;
  if (!out) return -1;
  memset(out, 0, sizeof *out);

  struct mission_reader r = { .doc = out, .block = SWAT3_MISSION_NO_INDEX };
  if (init_reader(&r.reader, text, len, &out->storage)) return -1;
  struct span pending = { NULL, NULL };
  int spare_brace = 0, officer_trailer = 0;
  while (r.reader.input.begin < r.reader.input.end) {
    struct span line = next_line(&r.reader);
    line = format == SWAT3_CUSTOM_CHAT ? trim(line) : uncomment(line);
    if (line.begin == line.end) continue;
    if (officer_trailer) goto fail;
    if (pending.begin) {
      if (!opening_line(line, pending, format) || open_block(&r, format, pending)) goto fail;
      pending.begin = NULL;
      continue;
    }
    if (span_eq(line, "}")) {
      if (r.block != SWAT3_MISSION_NO_INDEX)
        r.block = out->blocks[r.block].parent;
      else if (format == SWAT3_MISSION_SPRITES && out->nblocks && !spare_brace)
        spare_brace = 1;
      else
        goto fail;
      continue;
    }
    if (span_eq(line, "{")) {
      if (format == SWAT3_CUSTOM_CHAT && !out->nblocks) {
        static const char chat[] = "CustomChat";
        if (open_block(&r, format, (struct span){ chat, chat + sizeof chat - 1 })) goto fail;
        continue;
      }
      if (format != SWAT3_MISSION_CHARACTERS || spare_brace ||
          r.block == SWAT3_MISSION_NO_INDEX || out->blocks[r.block].nrows)
        goto fail;
      spare_brace = 1;
      continue;
    }
    if (spare_brace && format == SWAT3_MISSION_SPRITES) goto fail;
    if (r.block == SWAT3_MISSION_NO_INDEX || out->blocks[r.block].section == SWAT3_SECTION_MAP) {
      if (format == SWAT3_OFFICERS && !out->nblocks && line.end - line.begin >= 12 &&
          span_eq((struct span){ line.begin, line.begin + 12 }, "For example,"))
        continue;
      if (format == SWAT3_OFFICERS && out->nblocks &&
          out->blocks[out->nblocks - 1].section == SWAT3_SECTION_STRINGS && span_eq(line, "e")) {
        officer_trailer = 1;
        continue;
      }
      int inline_open = line.end[-1] == '{';
      if (inline_open) line.end--;
      struct span header = take(&line);
      if (header.begin == header.end || trim(line).begin < line.end) goto fail;
      if (inline_open) {
        if (open_block(&r, format, header)) goto fail;
      } else {
        pending = header;
      }
    } else if (mission_row(&r, line, format)) {
      goto fail;
    }
  }
  if (pending.begin || r.block != SWAT3_MISSION_NO_INDEX || !out->nblocks)
    goto fail;
  return 0;

fail:
  if (error_line && !r.reader.oom) *error_line = r.reader.line;
  swat3_fmt_free_mission_text(out);
  return -1;
}

void swat3_fmt_free_mission_text(struct swat3_mission_text *doc)
{
  if (!doc) return;
  free(doc->blocks);
  free(doc->rows);
  free(doc->fields);
  free(doc->storage);
  memset(doc, 0, sizeof *doc);
}

struct campaign_index { uint32_t id; size_t node; };

static int by_node_id(const void *lhs, const void *rhs)
{
  uint32_t a = ((const struct campaign_index *)lhs)->id;
  uint32_t b = ((const struct campaign_index *)rhs)->id;
  return (a > b) - (a < b);
}

static int by_priority(const void *lhs, const void *rhs)
{
  const struct swat3_campaign_branch *a = lhs, *b = rhs;
  if (a->priority != b->priority) return (a->priority > b->priority) - (a->priority < b->priority);
  return (a->line > b->line) - (a->line < b->line);
}

static size_t find_node(const struct campaign_index *index, size_t count, uint32_t id)
{
  struct campaign_index key = { .id = id };
  const struct campaign_index *entry = bsearch(&key, index, count, sizeof *index, by_node_id);
  return entry ? entry->node : SWAT3_MISSION_NO_INDEX;
}

static struct span next_record(struct reader *r)
{
  while (r->input.begin < r->input.end) {
    struct span line = uncomment(next_line(r));
    if (line.begin < line.end) return line;
  }
  return r->input;
}

static int campaign_branch(struct reader *r, struct span line, struct swat3_campaign_branch *out)
{
  uint32_t priority, id;
  if (unsigned_field(take(&line), &priority)) return -1;
  struct span condition = take(&line), subject = take(&line), target = take(&line);
  if (condition.begin == condition.end || *condition.begin != '[' ||
      subject.begin == subject.end || *subject.begin != '[' ||
      trim(line).begin < line.end)
    return -1;
  *out = (struct swat3_campaign_branch){
    .line = r->line, .priority = priority,
    .condition = store(r, condition), .subject = store(r, subject),
    .node = SWAT3_MISSION_NO_INDEX
  };
  if (!out->condition || !out->subject) return -1;
  if (span_eq(target, "[WIN]")) out->target = SWAT3_CAMPAIGN_WIN;
  else if (span_eq(target, "[LOSE]")) out->target = SWAT3_CAMPAIGN_LOSE;
  else {
    if (unsigned_field(target, &id) || !id) return -1;
    out->target = SWAT3_CAMPAIGN_NODE;
    out->node = id;
  }
  return 0;
}

int swat3_fmt_parse_campaign(const char *text, size_t len,
                            struct swat3_campaign *out, size_t *error_line)
{
  if (error_line) *error_line = 0;
  if (!out) return -1;
  memset(out, 0, sizeof *out);

  struct reader r;
  if (init_reader(&r, text, len, &out->storage)) return -1;
  size_t node_cap = 0, branch_cap = 0, start_line = 0;
  uint32_t start_id = 0;
  struct campaign_index *index = NULL;

  while (r.input.begin < r.input.end) {
    struct span line = next_record(&r);
    if (line.begin == line.end) break;
    int inline_open = line.end[-1] == '{';
    if (inline_open) line.end--;
    uint32_t id;
    if (unsigned_field(trim(line), &id) || (!inline_open && !span_eq(next_record(&r), "{")))
      goto fail;

    line = next_record(&r);
    if (id == 0) {
      if (start_line || !span_eq(take(&line), "[NONE]") ||
          unsigned_field(take(&line), &start_id) || !start_id || trim(line).begin < line.end)
        goto fail;
      start_line = r.line;
      if (!span_eq(next_record(&r), "}")) goto fail;
      continue;
    }

    if (line.begin == line.end || span_eq(line, "}") || span_eq(line, "{"))
      goto fail;
    struct swat3_campaign_node *nodes = grow(&r, out->nodes, &node_cap, out->nnodes, sizeof *nodes);
    if (!nodes) goto fail;
    out->nodes = nodes;
    struct swat3_campaign_node *node = &out->nodes[out->nnodes++];
    *node = (struct swat3_campaign_node){
      .id = id, .line = r.line, .scenario = store(&r, line), .first_branch = out->nbranches
    };
    if (!node->scenario) goto fail;
    while (!span_eq((line = next_record(&r)), "}")) {
      struct swat3_campaign_branch parsed;
      if (campaign_branch(&r, line, &parsed)) goto fail;
      struct swat3_campaign_branch *branches =
        grow(&r, out->branches, &branch_cap, out->nbranches, sizeof *branches);
      if (!branches) goto fail;
      out->branches = branches;
      branches[out->nbranches++] = parsed;
      node->nbranches++;
    }
    if (!node->nbranches) goto fail;
    qsort(out->branches + node->first_branch, node->nbranches, sizeof *out->branches, by_priority);
  }
  if (!start_line || !out->nnodes) goto fail;
  index = malloc(out->nnodes * sizeof *index);
  if (!index) {
    r.oom = 1;
    goto fail;
  }
  for (size_t i = 0; i < out->nnodes; i++)
    index[i] = (struct campaign_index){ out->nodes[i].id, i };
  qsort(index, out->nnodes, sizeof *index, by_node_id);
  for (size_t i = 1; i < out->nnodes; i++) {
    if (index[i - 1].id == index[i].id) {
      r.line = out->nodes[index[i].node].line;
      goto fail;
    }
  }
  out->start = find_node(index, out->nnodes, start_id);
  if (out->start == SWAT3_MISSION_NO_INDEX) {
    r.line = start_line;
    goto fail;
  }
  for (size_t i = 0; i < out->nbranches; i++) {
    struct swat3_campaign_branch *branch = &out->branches[i];
    if (branch->target != SWAT3_CAMPAIGN_NODE) continue;
    branch->node = find_node(index, out->nnodes, (uint32_t)branch->node);
    if (branch->node == SWAT3_MISSION_NO_INDEX) {
      r.line = branch->line;
      goto fail;
    }
  }
  free(index);
  return 0;

fail:
  free(index);
  if (error_line && !r.oom) *error_line = r.line;
  swat3_fmt_free_campaign(out);
  return -1;
}

void swat3_fmt_free_campaign(struct swat3_campaign *graph)
{
  if (!graph) return;
  free(graph->nodes);
  free(graph->branches);
  free(graph->storage);
  memset(graph, 0, sizeof *graph);
}
