/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include "fmt/shell.h"
#include "sim/text.h"
#include "vfs/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { \
  fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expr); return 1; \
} } while (0)

static int write_txt_file(const char *path, const char *data)
{
  FILE *f = fopen(path, "wb");
  if (!f) return -1;
  int rc = fputs(data, f);
  return fclose(f) || rc == EOF ? -1 : 0;
}

static int test_shared_text_resolver(void)
{
  const char *tmp = getenv("TMPDIR");
  if (!tmp || !*tmp) tmp = "/srv/storage/tmp";
  char root[320], swd[340], dat[360], glb[380], mdir[340], md1[360], md2[360], mlc[360];
  CHECK(snprintf(root, sizeof root, "%s/s3txt-XXXXXX", tmp) < (int)sizeof root && mkdtemp(root));
  snprintf(swd, sizeof swd, "%s/SWATDATA", root);
  snprintf(dat, sizeof dat, "%s/Data", swd);
  snprintf(glb, sizeof glb, "%s/Global", dat);
  snprintf(mdir, sizeof mdir, "%s/Missions", root);
  snprintf(md1, sizeof md1, "%s/mod1", root);
  snprintf(md2, sizeof md2, "%s/mod2", root);
  snprintf(mlc, sizeof mlc, "%s/MissionZ", mdir);
  char mlc_dat[380];
  snprintf(mlc_dat, sizeof mlc_dat, "%s/data", mlc);
  CHECK(!mkdir(swd, 0700) && !mkdir(dat, 0700) && !mkdir(glb, 0700) &&
        !mkdir(mdir, 0700) && !mkdir(md1, 0700) && !mkdir(md2, 0700) &&
        !mkdir(mlc, 0700) && !mkdir(mlc_dat, 0700));

  char p_base[400], p_menu[400], p_m1g[400], p_m1m[400], p_m2g[400], p_m2m[400], p_loc[400];
  snprintf(p_base, sizeof p_base, "%s/strings.dat", root);
  snprintf(p_menu, sizeof p_menu, "%s/MenuStrings.dat", glb);
  snprintf(p_m1g, sizeof p_m1g, "%s/modstrings.dat", md1);
  snprintf(p_m1m, sizeof p_m1m, "%s/modmenustrings.dat", md1);
  snprintf(p_m2g, sizeof p_m2g, "%s/modstrings.dat", md2);
  snprintf(p_m2m, sizeof p_m2m, "%s/modmenustrings.dat", md2);
  snprintf(p_loc, sizeof p_loc, "%s/strings.dat", mlc_dat);

  CHECK(!write_txt_file(p_base,
    "Strings\r\n{\r\n"
    "Loading_default\tFirst Default\\nLine2\r\n"
    "Loading_default\tSecond Default\r\n"
    "shared_key\tBase Val\r\n"
    "mod1_only\tFrom Base\r\n"
    "btn_flashbang\tFLASHBANG BASE\r\n"
    "}\r\n"));
  CHECK(!write_txt_file(p_menu,
    "Strings\r\n{\r\n"
    "MenuLabel\tMenu Base\r\n"
    "[Sec_1A]\r\nIntro [tag]\\n// keep comment\\nTail\r\n[End]\r\n"
    "}\r\n"));
  CHECK(!write_txt_file(p_m1g,
    "Strings\n{\nshared_key\tFrom Mod1\nmod1_only\tMod1 Only\n}\n"));
  CHECK(!write_txt_file(p_m1m,
    "Strings\n{\nMenuLabel\tMenu Mod1\n}\n"));
  CHECK(!write_txt_file(p_m2g,
    "Strings\n{\nshared_key\tFrom Mod2\n}\n"));
  CHECK(!write_txt_file(p_m2m,
    "Strings\n{\nMenuLabel\tMenu Mod2\n}\n"));
  CHECK(!write_txt_file(p_loc,
    "Strings\n{\nshared_key\tMission Local Override\n}\n"));

  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs && !swat3_vfs_mount_dir(vfs, root) &&
        !swat3_vfs_mount_dir(vfs, md1) && !swat3_vfs_mount_dir(vfs, md2));
  struct swat3_text_catalog cat;
  swat3_text_init(&cat);
  CHECK(!swat3_text_load(&cat, vfs));

  /* Duplicate Loading_default resolves first occurrence in base */
  const char *ld = swat3_text_find_global(&cat, "LOADING_default");
  CHECK(ld && !strcmp(ld, "First Default\\nLine2"));

  /* Later mounted mod overrides earlier mod and base; global/menu tables stay distinct */
  CHECK(!strcmp(swat3_text_find_global(&cat, "$shared_key"), "From Mod2"));
  CHECK(!strcmp(swat3_text_find_global(&cat, "mod1_only"), "Mod1 Only"));
  CHECK(!strcmp(swat3_text_find_menu(&cat, "#MenuLabel"), "Menu Mod2"));

  /* Unescape display keeps inline [brackets] and // inside multiline prose */
  const char *sec = swat3_text_find_menu(&cat, "sec_1a");
  CHECK(sec != NULL);
  char disp[128];
  swat3_text_unescape_display(sec, disp, sizeof disp);
  CHECK(!strcmp(disp, "Intro [tag]\n// keep comment\nTail"));

  /* Missing placeholder & CON label resolution */
  char scratch[64];
  CHECK(!strcmp(swat3_text_resolve(&cat, "$missing_lbl", scratch, sizeof scratch),
                "missing_lbl not found"));
  CHECK(!strcmp(swat3_text_resolve_con_label(&cat, "#btn_flashbang", scratch, sizeof scratch),
                "FLASHBANG BASE"));
  CHECK(!strcmp(swat3_text_resolve_con_label(&cat, "#unseen_con", scratch, sizeof scratch),
                "unseen_con not found"));
  CHECK(!strcmp(swat3_text_resolve_con_label(&cat, "Literal Text", scratch, sizeof scratch),
                "Literal Text"));

  /* Mission-local override highest priority and cleared cleanly */
  swat3_text_load_mission(&cat, vfs, "MissionZ", 1);
  CHECK(!strcmp(swat3_text_find(&cat, "shared_key"), "Mission Local Override"));
  swat3_text_clear_mission(&cat);
  CHECK(!strcmp(swat3_text_find(&cat, "shared_key"), "From Mod2"));

  swat3_text_free(&cat);
  swat3_vfs_destroy(vfs);
  unlink(p_base); unlink(p_menu); unlink(p_m1g); unlink(p_m1m);
  unlink(p_m2g); unlink(p_m2m); unlink(p_loc);
  rmdir(mlc_dat); rmdir(mlc); rmdir(md2); rmdir(md1); rmdir(mdir);
  rmdir(glb); rmdir(dat); rmdir(swd); rmdir(root);
  return 0;
}

static int synthetic(void)
{
  static const char menu[] =
    "MenuInfo\r\n{\r\n"
    " Screen\n // heading comment\n {\n First 3\t-2\n"
    "  Buttons\n  {\n  Synthetic 3 4 5\n  } // done\n"
    " Last 4 5\n }\n Screen\n {\n }\n}";
  struct swat3_menu_tree tree;
  size_t error_line;
  CHECK(!swat3_fmt_parse_menu(menu, sizeof(menu) - 1, &tree, &error_line));
  CHECK(tree.nblocks == 4 && tree.nrows == 3);
  CHECK(tree.blocks[0].parent == SWAT3_SHELL_NO_INDEX);
  CHECK(tree.blocks[1].line == 3 && tree.blocks[1].end_line == 12);
  CHECK(tree.blocks[1].nrows == 2 && tree.blocks[1].subtree_end == 3);
  CHECK(tree.rows[0].block == 1 && tree.rows[1].block == 2 && tree.rows[2].block == 1);
  CHECK(!strcmp(tree.blocks[1].name, tree.blocks[3].name));
  const char *word = tree.rows[2].text;
  size_t n;
  CHECK(swat3_shell_next_word(&word, &n) && n == 4);
  CHECK(swat3_shell_next_word(&word, &n) && n == 1 && word[-1] == '4');
  swat3_fmt_free_menu(&tree);
  CHECK(swat3_fmt_parse_menu(menu, sizeof(menu) - 2, &tree, &error_line) == -1);
  CHECK(!tree.storage && error_line == 16);

  static const char labels[] =
    "Strings\r\n{\r\n"
    " X\tAlpha beta // a comment\r\n x\tSecond\r\n"
    " [Y]\r\n  A [bracket] \\n\r\n\r\n[More]\r\n// prose\r\n [eND] \r\n}\r\n";
  struct swat3_shell_strings strings;
  CHECK(!swat3_fmt_parse_shell_strings(labels, sizeof(labels) - 1, &strings, &error_line));
  CHECK(strings.nentries == 3 && strings.entries[2].end_line == 10);
  CHECK(!strcmp(swat3_shell_find_string(&strings, "x")->value, "Alpha beta"));
  CHECK(!strcmp(strings.entries[2].value, "  A [bracket] \\n\n\n[More]\n// prose"));
  char scratch[32];
  CHECK(!strcmp(swat3_shell_resolve_string(&strings, "missing", scratch, sizeof(scratch)),
                "missing not found"));
  CHECK(!swat3_shell_resolve_string(&strings, "missing", scratch, 8));
  swat3_fmt_free_shell_strings(&strings);
  CHECK(swat3_fmt_parse_shell_strings(labels, sizeof(labels) - 10, &strings, &error_line) == -1);
  CHECK(!strings.storage && error_line == 5);

  static const char script_text[] =
    "# ignore\r\nPROMPT Synthetic Prompt_ID Art 0 0 640 480 0\r\n"
    "promptctrl \"textbutton 6 1 2 (((id)1) (#label) (alpha; beta))\"\r\n"
    "mapkey -A \"alpha; beta\"; // tail\r\nrun synthetic.con\r\n";
  struct swat3_con_script script;
  CHECK(!swat3_fmt_parse_con(script_text, sizeof(script_text) - 1, &script, &error_line));
  CHECK(script.ndirectives == 4);
  CHECK(script.directives[0].kind == SWAT3_CON_PROMPT && script.directives[0].line == 2);
  CHECK(!strcmp(script.directives[0].id, "Prompt_ID"));
  CHECK(script.directives[1].kind == SWAT3_CON_CONTROL);
  CHECK(!strcmp(script.directives[1].arg, "textbutton"));
  CHECK(!strcmp(script.directives[1].value, "6 1 2 (((id)1) (#label) (alpha; beta))"));
  CHECK(script.directives[2].kind == SWAT3_CON_MAPKEY);
  CHECK(!strcmp(script.directives[2].arg, "-A") && !strcmp(script.directives[2].value, "alpha; beta"));
  CHECK(script.directives[3].kind == SWAT3_CON_RUN);
  swat3_fmt_free_con(&script);
  CHECK(swat3_fmt_parse_con("mapkey +A \"", 11, &script, &error_line) == -1);
  CHECK(!script.storage && error_line == 1);

  const char credit_text[] = "\r\n[ Title\r\n Member Name \t\n\n";
  struct swat3_credits credits;
  CHECK(!swat3_fmt_parse_credits(credit_text, sizeof(credit_text) - 1, &credits, &error_line));
  CHECK(credits.nlines == 4 && credits.lines[0].kind == SWAT3_CREDIT_BLANK);
  CHECK(credits.lines[1].kind == SWAT3_CREDIT_HEADING && !strcmp(credits.lines[1].text, "Title"));
  CHECK(credits.lines[2].kind == SWAT3_CREDIT_TEXT && !strcmp(credits.lines[2].text, "Member Name"));
  CHECK(credits.lines[3].kind == SWAT3_CREDIT_BLANK);
  swat3_fmt_free_credits(&credits);

  /* 4x2 bottom-up 24-bit BMP. Two adjacent metrics and a black padding pixel. */
  uint8_t bitmap[78] = {
    [0] = 'B', [1] = 'M', [2] = 78, [10] = 54, [14] = 40,
    [18] = 4, [22] = 2, [26] = 1, [28] = 24,
    [54] = 255, [56] = 255, [57] = 255, [58] = 255, [59] = 255,
    [66] = 254, [68] = 255, [70] = 128, [71] = 128, [73] = 64, [74] = 64
  };
  struct swat3_bitmap_font font;
  CHECK(!swat3_fmt_load_bitmap_font(bitmap, sizeof(bitmap), &font));
  CHECK(font.nmarks == 2 && font.marks[0] == 1 && font.marks[1] == 2);
  CHECK(!(font.image.px[0] & 255u) && !(font.image.px[1] & 255u));
  CHECK(font.image.px[4] == 0xff00ff00u && font.image.px[5] == 0xffffffffu);
  CHECK(font.image.px[6] == 0x000000ffu);
  swat3_fmt_free_bitmap_font(&font);
  memset(bitmap + 69, 0, 6);
  CHECK(swat3_fmt_load_bitmap_font(bitmap, sizeof(bitmap), &font) == -1);
  CHECK(!font.image.px && !font.marks);
  CHECK(!test_shared_text_resolver());
  return 0;
}

static uint8_t *read_member(struct swat3_vfs *vfs, const char *path, size_t *len)
{
  uint8_t *data = NULL;
  if (swat3_vfs_slurp(vfs, path, &data, len)) fprintf(stderr, "Can't read %s\n", path);
  return data;
}

static int menu_index(struct swat3_vfs *vfs, FILE *index)
{
  size_t len, error_line;
  uint8_t *data = read_member(vfs, "SWATDATA/Data/Global/MENU.DAT", &len);
  CHECK(data);
  struct swat3_menu_tree tree;
  int rc = swat3_fmt_parse_menu((const char *)data, len, &tree, &error_line);
  free(data);
  if (rc) fprintf(stderr, "MENU.DAT parse failed at line %zu\n", error_line);
  CHECK(!rc);
  CHECK(tree.nblocks == 3123);

  size_t seen = 0, rows = 0;
  char row[1024];
  while (fgets(row, sizeof(row), index)) {
    size_t start, end, count;
    char label[128], parent[32];
    if (sscanf(row, "| %zu–%zu | %31s | `%127[^`]` | %zu |",
               &start, &end, parent, label, &count) != 5) continue;
    CHECK(seen < tree.nblocks);
    const struct swat3_menu_block *block = &tree.blocks[seen++];
    if (block->line != start || block->end_line != end || block->nrows != count ||
        strcmp(block->name, label)) {
      fprintf(stderr, "MENU.DAT expected %s at %zu–%zu with %zu rows, got %s at %zu–%zu with %zu rows\n",
              label, start, end, count, block->name, block->line, block->end_line, block->nrows);
      return 1;
    }
    if (!strcmp(parent, "—")) {
      CHECK(block->parent == SWAT3_SHELL_NO_INDEX);
    } else {
      CHECK(block->parent < seen - 1);
      CHECK(tree.blocks[block->parent].line == strtoul(parent, NULL, 10));
      CHECK(tree.blocks[block->parent].subtree_end >= block->subtree_end);
    }
    rows += count;
  }
  CHECK(!ferror(index) && seen == tree.nblocks && rows == tree.nrows);
  swat3_fmt_free_menu(&tree);
  return 0;
}

static int check_script(struct swat3_vfs *vfs, const char *file, const char *prompt,
                        size_t expected_controls, size_t expected_keys)
{
  char path[256];
  snprintf(path, sizeof(path), "%s%s", strcmp(file, "lmsdebrief.con") ? "SWATDATA/ConFiles/" : "",
           file);
  size_t len, error_line;
  uint8_t *data = read_member(vfs, path, &len);
  CHECK(data);
  struct swat3_con_script script;
  int rc = swat3_fmt_parse_con((const char *)data, len, &script, &error_line);
  free(data);
  if (rc) fprintf(stderr, "%s parse failed at line %zu\n", path, error_line);
  CHECK(!rc);
  size_t prompts = 0, controls = 0, keys = 0, runs = 0;
  for (size_t i = 0; i < script.ndirectives; i++) {
    const struct swat3_con_directive *d = &script.directives[i];
    switch (d->kind) {
      case SWAT3_CON_PROMPT:
        CHECK(!strcmp(d->id, prompt));
        prompts++;
        break;
      case SWAT3_CON_CONTROL: controls++; break;
      case SWAT3_CON_MAPKEY: keys++; break;
      case SWAT3_CON_RUN:
        CHECK(!strcmp(file, "Console.con") && !strcmp(d->arg, "pcontrol.con"));
        runs++;
        break;
      case SWAT3_CON_OTHER:
        fprintf(stderr, "%s:%zu: unindexed directive %s\n", path, d->line, d->opcode);
        swat3_fmt_free_con(&script);
        return 1;
    }
  }
  if (controls != expected_controls || keys != expected_keys)
    fprintf(stderr, "%s has %zu controls and %zu bindings\n", path, controls, keys);
  CHECK(controls == expected_controls && keys == expected_keys);
  CHECK(prompts == (size_t)(strcmp(prompt, "—") != 0));
  CHECK(runs == (size_t)(!strcmp(file, "Console.con")));
  swat3_fmt_free_con(&script);
  return 0;
}

static int load_strings(struct swat3_vfs *vfs, const char *path, struct swat3_shell_strings *out)
{
  size_t len, error_line;
  uint8_t *data = read_member(vfs, path, &len);
  CHECK(data);
  int rc = swat3_fmt_parse_shell_strings((const char *)data, len, out, &error_line);
  free(data);
  if (rc) fprintf(stderr, "%s parse failed at line %zu\n", path, error_line);
  CHECK(!rc);
  return 0;
}

static const struct swat3_shell_string *next_string(const struct swat3_shell_strings *strings,
                                                     size_t *cursor, int multiline)
{
  while (*cursor < strings->nentries) {
    const struct swat3_shell_string *entry = &strings->entries[(*cursor)++];
    if ((entry->line != entry->end_line) == multiline) return entry;
  }
  return NULL;
}

static int data_index(struct swat3_vfs *vfs, FILE *index)
{
  struct swat3_shell_strings menu, global;
  CHECK(!load_strings(vfs, "SWATDATA/Data/Global/MenuStrings.dat", &menu));
  CHECK(!load_strings(vfs, "strings.dat", &global));
  CHECK(menu.nentries == 1108 && global.nentries == 1114);
  size_t scripts = 0, sections = 0, labels = 0, records = 0, bracket_lines = 0;
  size_t section_cursor = 0, label_cursor = 0;
  enum { CON, MULTILINE, LABELS, STRINGS } table = CON;
  char row[1024];
  while (fgets(row, sizeof(row), index)) {
    if (!strncmp(row, "### MenuStrings multiline sections", 33)) table = MULTILINE;
    else if (!strncmp(row, "### MenuStrings single-line labels", 33)) table = LABELS;
    else if (!strncmp(row, "### strings.dat records", 23)) table = STRINGS;
    else if (table == STRINGS && !strncmp(row, "## ", 3)) break;
    if (table == CON) {
      char file[128], prompt[128];
      size_t controls, keys;
      if (sscanf(row, "| `%127[^`]` | `%127[^`]` | %zu | %zu |",
                 file, prompt, &controls, &keys) != 4) {
        if (sscanf(row, "| `%127[^`]` | — | %zu | %zu |", file, &controls, &keys) != 3)
          continue;
        strcpy(prompt, "—");
      }
      CHECK(!check_script(vfs, file, prompt, controls, keys));
      scripts++;
    } else if (table == MULTILINE) {
      size_t start, end;
      char key[128];
      if (sscanf(row, "| %zu–%zu | `%127[^`]` |", &start, &end, key) != 3) continue;
      const struct swat3_shell_string *entry = next_string(&menu, &section_cursor, 1);
      CHECK(entry);
      if (entry->line != start || entry->end_line != end || strcmp(entry->key, key))
        fprintf(stderr, "MenuStrings expected %s %zu–%zu, got %s %zu–%zu\n",
                key, start, end, entry->key, entry->line, entry->end_line);
      CHECK(entry->line == start && entry->end_line == end && !strcmp(entry->key, key));
      for (const char *p = entry->value; p; ) {
        p += strspn(p, " \t");
        bracket_lines += *p == '[';
        p = strchr(p, '\n');
        if (p) p++;
      }
      sections++;
    } else {
      size_t line;
      if (sscanf(row, "| %zu |", &line) != 1) continue;
      if (table == LABELS) {
        const struct swat3_shell_string *entry = next_string(&menu, &label_cursor, 0);
        CHECK(entry && entry->line == line);
        labels++;
      } else {
        CHECK(records < global.nentries && global.entries[records].line == line);
        CHECK(global.entries[records].end_line == line);
        records++;
      }
    }
  }
  CHECK(!ferror(index) && scripts == 86 && sections == 607 && labels == 501 && records == 1114);
  CHECK(bracket_lines == 7);
  const struct swat3_shell_string *first = swat3_shell_find_string(&global, "loading_DEFAULT");
  CHECK(first && first->line == 262);
  size_t occurrences = 0;
  for (size_t i = 0; i < global.nentries; i++) {
    const struct swat3_shell_string *entry = &global.entries[i];
    const struct swat3_shell_string *resolved = swat3_shell_find_string(&global, entry->key);
    if (resolved != first) {
      CHECK(resolved == entry);
      continue;
    }
    CHECK(entry->line == 262 || entry->line == 284);
    CHECK(!strcmp(entry->value, first->value));
    occurrences++;
  }
  CHECK(occurrences == 2);
  {
    struct swat3_text_catalog cat;
    swat3_text_init(&cat);
    CHECK(!swat3_text_load(&cat, vfs));
    CHECK(cat.menu_base.nentries == 1108 && cat.global_base.nentries == 1114);
    for (size_t i = 0; i < cat.menu_base.nentries; i++) {
      const char *k = cat.menu_base.entries[i].key;
      const char *v = swat3_text_find_menu(&cat, k);
      const struct swat3_shell_string *ref = swat3_shell_find_string(&menu, k);
      CHECK(v && ref && !strcmp(v, ref->value));
    }
    for (size_t i = 0; i < cat.global_base.nentries; i++) {
      const char *k = cat.global_base.entries[i].key;
      const char *v = swat3_text_find_global(&cat, k);
      const struct swat3_shell_string *ref = swat3_shell_find_string(&global, k);
      CHECK(v && ref && !strcmp(v, ref->value));
    }
    swat3_text_free(&cat);
  }
  swat3_fmt_free_shell_strings(&menu);
  swat3_fmt_free_shell_strings(&global);
  return 0;
}

static int check_credits(struct swat3_vfs *vfs)
{
  size_t len;
  uint8_t *data = read_member(vfs, "SWATDATA/Data/Global/credits.dat", &len);
  CHECK(data);
  struct swat3_credits credits;
  int rc = swat3_fmt_parse_credits((const char *)data, len, &credits, NULL);
  free(data);
  CHECK(!rc);
  CHECK(credits.nlines == 299);
  size_t headings = 0, entries = 0;
  for (size_t i = 0; i < credits.nlines; i++) {
    headings += credits.lines[i].kind == SWAT3_CREDIT_HEADING;
    entries += credits.lines[i].kind == SWAT3_CREDIT_TEXT;
  }
  CHECK(headings == 43 && entries == 169);
  swat3_fmt_free_credits(&credits);
  return 0;
}

static int check_fonts(struct swat3_vfs *vfs, FILE *index)
{
  char row[1024];
  size_t regular = 0, chat = 0;
  while (fgets(row, sizeof(row), index)) {
    char path[256];
    unsigned width, height, first, last;
    size_t marks;
    if (sscanf(row, "| `%255[^`]` | %u | %u | %zu | %u | %u |",
               path, &width, &height, &marks, &first, &last) != 6) continue;
    char member[512];
    snprintf(member, sizeof(member), "SWATDATA/Shellart/%s", path);
    size_t len;
    uint8_t *data = read_member(vfs, member, &len);
    CHECK(data);
    struct swat3_bitmap_font font;
    int rc = swat3_fmt_load_bitmap_font(data, len, &font);
    free(data);
    CHECK(!rc);
    if (font.nmarks != marks) fprintf(stderr, "%s: %zu font marks\n", path, font.nmarks);
    CHECK(font.image.w == width && font.image.h == height && font.nmarks == marks);
    CHECK(font.marks[0] == first && font.marks[marks - 1] == last);
    for (size_t i = 1; i < font.nmarks; i++) CHECK(font.marks[i - 1] < font.marks[i]);
    for (unsigned x = 0; x < width; x++) CHECK(!(font.image.px[x] & 0xffu));
    swat3_fmt_free_bitmap_font(&font);
    if (!strncmp(path, "Fonts/", 6)) regular++;
    else chat++;
  }
  CHECK(!ferror(index) && regular == 50 && chat == 5);
  return 0;
}

static int check_index(struct swat3_vfs *vfs, const char *source, const char *file,
                       int (*test)(struct swat3_vfs *, FILE *))
{
  char path[4096];
  int size = snprintf(path, sizeof(path), "%s/%s", source, file);
  CHECK(size > 0 && (size_t)size < sizeof(path));
  FILE *index = fopen(path, "r");
  CHECK(index);
  int result = test(vfs, index);
  fclose(index);
  return result;
}

static int owner_data(const char *root, const char *source)
{
  struct swat3_vfs *vfs = swat3_vfs_create();
  CHECK(vfs);
  char path[4096];
  int size = snprintf(path, sizeof(path), "%s/Swatdata.res", root);
  CHECK(size > 0 && (size_t)size < sizeof(path));
  CHECK(!swat3_vfs_mount_zip(vfs, path));
  int result = check_index(vfs, source, "plan/PAR-R4-MENU.md", menu_index) ||
               check_index(vfs, source, "plan/PAR-R4-DATA.md", data_index) ||
               check_credits(vfs) ||
               check_index(vfs, source, "formats/shell-bitmap-fonts.md", check_fonts);
  swat3_vfs_destroy(vfs);
  return result;
}

int main(int argc, char **argv)
{
  if (argc == 1) return synthetic();
  if (argc != 3 || strcmp(argv[1], "--owner")) return 2;
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  return root && *root ? owner_data(root, argv[2]) : 77;
}
