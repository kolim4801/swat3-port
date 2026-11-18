/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "fmt/mission.h"
#include "vfs/vfs.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { \
  fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); return 1; \
} } while (0)

static int synthetic(void)
{
  const char sse[] =
    "Mission_Info {\r\n"
    "MapName example // comment\r\nShortName A\r\n"
    "[FullDesc]\r\nfirst { paragraph\r\n\r\nsecond // paragraph\r\n[End]\r\n"
    "LoadingText line one \\n line two\r\n}\r\n"
    "Objectives\r\n{\r\nPerson Rescue 1\r\n}\r\n"
    "SWAT_Start {\nUpper level\tcell1 cell2 cell3\n}\n"
    "Terr_Start {\nLower level\tcell4\n}\n"
    "Characters {\nmodel id [Display Name] Rescue None 5 None 0 100 "
    "0 1 0 1 0 0 1 0 0 "
    "a b c d e f g h i j k l m n o p q r s t u v w\n}";
  struct swat3_mission_text doc;
  size_t line;
  CHECK(!swat3_fmt_parse_mission_text(sse, sizeof sse - 1, SWAT3_MISSION_SSE, &doc, &line));
  CHECK(doc.nblocks == 5 && doc.nrows == 8);
  CHECK(!strcmp(doc.fields[doc.rows[2].first_field + 1],
                "first { paragraph\r\n\r\nsecond // paragraph"));
  const char **entry = doc.fields + doc.rows[5].first_field;
  CHECK(doc.rows[5].nfields == 4 && !strcmp(entry[0], "Upper level") && !strcmp(entry[3], "cell3"));
  const char **character = doc.fields + doc.rows[7].first_field;
  CHECK(doc.rows[7].nfields == 41 && !strcmp(character[2], "[Display Name]"));
  CHECK(!strcmp(character[5], "5") && !strcmp(character[8], "100") && !strcmp(character[40], "w"));
  swat3_fmt_free_mission_text(&doc);

  const char broken[] = "Mission_Info {\n[FullDesc]\nunclosed\n}";
  CHECK(swat3_fmt_parse_mission_text(broken, sizeof broken - 1, SWAT3_MISSION_SSE, &doc, &line));
  CHECK(line == 4 && doc.blocks == NULL && doc.fields == NULL && doc.storage == NULL);

  const char roster[] = "Characters\n{\n{\n"
    "id1 1 2 3 4 5 model armor Long Name       id2\t6\t7\t8\t9\t0\tmodel2 armor2 Another Person\n}\n";
  CHECK(!swat3_fmt_parse_mission_text(roster, sizeof roster - 1, SWAT3_MISSION_CHARACTERS, &doc, &line));
  CHECK(doc.nrows == 2 && doc.rows[0].line == 4 && doc.rows[1].line == 4);
  CHECK(!strcmp(doc.fields[8], "Long Name") && !strcmp(doc.fields[9], "id2"));
  CHECK(!strcmp(doc.fields[17], "Another Person"));
  swat3_fmt_free_mission_text(&doc);

  const char params[] = "Effects {\nfx Class (offset=(1, 2, 3), name=example) // note\n}";
  CHECK(!swat3_fmt_parse_mission_text(params, sizeof params - 1, SWAT3_MISSION_EFFECTS, &doc, &line));
  CHECK(doc.nrows == 1 && doc.rows[0].nfields == 3);
  CHECK(!strcmp(doc.fields[2], "(offset=(1, 2, 3), name=example)"));
  swat3_fmt_free_mission_text(&doc);

  const char campaign[] = "0 {\n[NONE] 40\n}\n"
    "3 {\nSecond scenario\n1 [RESULT] [NONE] [WIN]\n}\n"
    "40\n{\nFirst scenario\n2 [RESULT] [NONE] [LOSE]\n1 [OBJECTIVE PASSED] [Person id] 3\n}";
  struct swat3_campaign graph;
  CHECK(!swat3_fmt_parse_campaign(campaign, sizeof campaign - 1, &graph, &line));
  CHECK(graph.start == 1 && graph.nnodes == 2 && graph.nbranches == 3);
  CHECK(!strcmp(graph.nodes[1].scenario, "First scenario"));
  CHECK(graph.branches[0].target == SWAT3_CAMPAIGN_WIN);
  CHECK(graph.branches[1].target == SWAT3_CAMPAIGN_NODE && graph.branches[1].node == 0);
  CHECK(!strcmp(graph.branches[1].subject, "[Person id]"));
  CHECK(graph.branches[2].target == SWAT3_CAMPAIGN_LOSE);
  swat3_fmt_free_campaign(&graph);

  const char dangling[] = "0 {\n[NONE] 3\n}\n3 {\nExample\n1 [RESULT] [NONE] 8\n}";
  CHECK(swat3_fmt_parse_campaign(dangling, sizeof dangling - 1, &graph, &line));
  CHECK(line == 6 && graph.nnodes == 0 && graph.nodes == NULL && graph.branches == NULL);
  return 0;
}

static int read_doc(struct swat3_vfs *v, const char *path, enum swat3_mission_format format,
                    struct swat3_mission_text *doc)
{
  uint8_t *buf;
  size_t len, line;
  if (swat3_vfs_slurp(v, path, &buf, &len)) return 77;
  int rc = swat3_fmt_parse_mission_text((const char *)buf, len, format, doc, &line);
  free(buf);
  if (rc) fprintf(stderr, "%s:%zu: invalid mission data\n", path, line);
  return rc;
}

static int check_campaign(struct swat3_vfs *v, const char *path)
{
  uint8_t *buf;
  size_t len, line;
  CHECK(!swat3_vfs_slurp(v, path, &buf, &len));
  struct swat3_campaign graph;
  int rc = swat3_fmt_parse_campaign((const char *)buf, len, &graph, &line);
  free(buf);
  if (rc) fprintf(stderr, "%s:%zu: invalid campaign\n", path, line);
  CHECK(!rc);
  static const uint32_t route[] = { 1, 7055, 141, 8625, 8713, 5248, 6226 };
  CHECK(graph.nnodes == sizeof route / sizeof route[0] && graph.nbranches == 2 * graph.nnodes);
  size_t node = graph.start;
  for (size_t i = 0; i < graph.nnodes; i++) {
    CHECK(node < graph.nnodes && graph.nodes[node].id == route[i]);
    char sse[256];
    int n = snprintf(sse, sizeof sse, "Scenarios/%s.sse", graph.nodes[node].scenario);
    CHECK(n > 0 && (size_t)n < sizeof sse);
    CHECK(!swat3_vfs_slurp(v, sse, &buf, &len));
    free(buf);
    const struct swat3_campaign_branch *branch = graph.branches + graph.nodes[node].first_branch;
    CHECK(graph.nodes[node].nbranches == 2 && branch[1].target == SWAT3_CAMPAIGN_LOSE);
    CHECK(branch[0].target == (i + 1 < graph.nnodes ? SWAT3_CAMPAIGN_NODE : SWAT3_CAMPAIGN_WIN));
    node = branch[0].node;
  }
  swat3_fmt_free_campaign(&graph);
  return 0;
}

static int owner_data(const char *root)
{
  struct swat3_vfs *v = swat3_vfs_create();
  CHECK(v && !swat3_vfs_mount_gamedata(v, root));
  struct swat3_mission_text doc;
  CHECK(!read_doc(v, "SWATDATA/Data/Global/objectives.dat", SWAT3_GLOBAL_OBJECTIVES, &doc));
  CHECK(doc.nblocks == 20);
  swat3_fmt_free_mission_text(&doc);
  CHECK(!check_campaign(v, "Campaigns/SWAT3 Tactical GOTY 10 Man Career.dat"));

  char dir_path[4096], path[4096];
  int n = snprintf(dir_path, sizeof dir_path, "%s/Scenarios", root);
  CHECK(n > 0 && (size_t)n < sizeof dir_path);
  DIR *dir = opendir(dir_path);
  CHECK(dir);
  size_t scenarios = 0, characters = 0, max_fields = 0;
  const struct dirent *entry;
  while ((entry = readdir(dir))) {
    size_t len = strlen(entry->d_name);
    if (len < 5 || strcmp(entry->d_name + len - 4, ".sse")) continue;
    n = snprintf(path, sizeof path, "Scenarios/%s", entry->d_name);
    CHECK(n > 0 && (size_t)n < sizeof path);
    CHECK(!read_doc(v, path, SWAT3_MISSION_SSE, &doc));
    CHECK(doc.nblocks == 5);
    for (size_t i = 0; i < doc.nblocks; i++) {
      const struct swat3_mission_block *b = doc.blocks + i;
      if (b->section != SWAT3_SECTION_CHARACTERS) continue;
      characters += b->nrows;
      for (size_t j = 0; j < b->nrows; j++) {
        size_t width = doc.rows[b->first_row + j].nfields;
        if (width > max_fields) max_fields = width;
      }
    }
    swat3_fmt_free_mission_text(&doc);
    scenarios++;
  }
  closedir(dir);
  CHECK(scenarios == 8 && characters == 60 && max_fields == 41);

  static const struct {
    const char *path;
    enum swat3_mission_format format;
    size_t count;
  } overlays[] = {
    { "data/missioninfo.dat", SWAT3_MISSION_INFO, 11 },
    { "data/missionobjectives.dat", SWAT3_MISSION_OBJECTIVES, 11 },
    { "data/missioncharacters.dat", SWAT3_MISSION_CHARACTERS, 4 },
    { "data/missionskins.dat", SWAT3_MISSION_SKINS, 3 },
    { "data/missioneffects.dat", SWAT3_MISSION_EFFECTS, 1 },
    { "data/missionsprites.dat", SWAT3_MISSION_SPRITES, 11 }
  };
  size_t found[sizeof overlays / sizeof overlays[0]] = {0};
  n = snprintf(dir_path, sizeof dir_path, "%s/Missions", root);
  CHECK(n > 0 && (size_t)n < sizeof dir_path);
  dir = opendir(dir_path);
  CHECK(dir);
  while ((entry = readdir(dir))) {
    size_t len = strlen(entry->d_name);
    if (len < 5 || strcmp(entry->d_name + len - 4, ".zip")) continue;
    n = snprintf(path, sizeof path, "%s/%s", dir_path, entry->d_name);
    CHECK(n > 0 && (size_t)n < sizeof path);
    struct swat3_vfs *mission = swat3_vfs_create();
    CHECK(mission && !swat3_vfs_mount_zip(mission, path));
    for (size_t i = 0; i < sizeof overlays / sizeof overlays[0]; i++) {
      int rc = read_doc(mission, overlays[i].path, overlays[i].format, &doc);
      if (rc == 77) continue;
      if (rc) fprintf(stderr, "archive: %s\n", entry->d_name);
      CHECK(!rc);
      if (i == 0) CHECK(doc.nblocks == 5 && doc.blocks[1].parent == 0);
      if (i == 2 && !strcmp(entry->d_name, "CivilUnrest.zip")) {
        CHECK(doc.nrows == 16 && doc.rows[0].line == 8 && doc.rows[1].line == 8);
        CHECK(doc.rows[0].nfields == 9 && doc.rows[1].nfields == 9);
        CHECK(!strcmp(doc.fields[doc.rows[0].first_field], "D_PASKO"));
        CHECK(!strcmp(doc.fields[doc.rows[1].first_field], "EGOR"));
      }
      if (i == 5 && !strcmp(entry->d_name, "CivilUnrest.zip")) CHECK(doc.nrows == 362);
      swat3_fmt_free_mission_text(&doc);
      found[i]++;
    }
    swat3_vfs_destroy(mission);
  }
  closedir(dir);
  for (size_t i = 0; i < sizeof overlays / sizeof overlays[0]; i++)
    CHECK(found[i] == overlays[i].count);
  for (size_t i = 0; i < sizeof overlays / sizeof overlays[0]; i++) {
    n = snprintf(path, sizeof path, "Tools/Worldcraft/sample/%s", overlays[i].path);
    CHECK(n > 0 && (size_t)n < sizeof path);
    int rc = read_doc(v, path, overlays[i].format, &doc);
    if (i == 0 || i == 1 || i == 5) {
      CHECK(!rc);
      swat3_fmt_free_mission_text(&doc);
    } else {
      CHECK(rc == 77);
    }
  }
  swat3_vfs_destroy(v);
  return 0;
}

int main(int argc, char **argv)
{
  if (argc == 1) return synthetic();
  if (argc != 2 || strcmp(argv[1], "--owner")) return 2;
  const char *root = getenv("SWAT3_TEST_GAMEDATA");
  return root && *root ? owner_data(root) : 77;
}
