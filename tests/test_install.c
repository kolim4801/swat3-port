/* SPDX-License-Identifier: GPL-3.0-or-later */
/* L1 gate: TDD test for tools/install/swat3port-install.sh (LEGAL.md §2). */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(cond) do { \
  if (!(cond)) { \
    fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    return 1; \
  } \
} while (0)

static int run_cmd(const char *cmd)
{
  int st = system(cmd);
  if (st == -1 || !WIFEXITED(st))
    return -1;
  return WEXITSTATUS(st);
}

int main(void)
{
  char tmp[192];
  CHECK(snprintf(tmp, sizeof tmp, "%s/swat3_inst_XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : ".") < (int)sizeof tmp);
  CHECK(mkdtemp(tmp) != NULL);

  char src[256], dst[256], bad[256], man[256], f1[300], sfile[300], cmd[1024];
  snprintf(src, sizeof src, "%s/src", tmp);
  snprintf(dst, sizeof dst, "%s/dst", tmp);
  snprintf(bad, sizeof bad, "%s/bad", tmp);
  snprintf(man, sizeof man, "%s/manifest.sha256", tmp);
  CHECK(mkdir(src, 0755) == 0);

  snprintf(f1, sizeof f1, "%s/Swatdata.res", src);
  FILE *fp = fopen(f1, "wb");
  CHECK(fp != NULL);
  const char *payload = "SWAT3_SYNTHETIC_ARCHIVE_BYTES\n";
  CHECK(fwrite(payload, 1, strlen(payload), fp) == strlen(payload));
  fclose(fp);

  /* Known SHA-256 of "SWAT3_SYNTHETIC_ARCHIVE_BYTES\n": compute via manifest helper */
  snprintf(cmd, sizeof cmd,
           "(cd '%s' && (sha256sum Swatdata.res 2>/dev/null || shasum -a 256 Swatdata.res)) > '%s'",
           src, man);
  CHECK(run_cmd(cmd) == 0);

  /* 1. Missing --source -> exit 2 */
  snprintf(cmd, sizeof cmd, "/bin/sh '%s/tools/install/swat3port-install.sh' --yes >/dev/null 2>&1",
           SWAT3_ROOT_DIR);
  CHECK(run_cmd(cmd) == 2);

  /* 2. Valid source + matching manifest -> exit 0, copies Swatdata.res + settings.ini */
  snprintf(cmd, sizeof cmd,
           "/bin/sh '%s/tools/install/swat3port-install.sh' --yes --source '%s' --dest '%s' --manifest '%s' >/dev/null 2>&1",
           SWAT3_ROOT_DIR, src, dst, man);
  CHECK(run_cmd(cmd) == 0);

  snprintf(sfile, sizeof sfile, "%s/gamedata/Swatdata.res", dst);
  struct stat sb;
  CHECK(stat(sfile, &sb) == 0 && (size_t)sb.st_size == strlen(payload));
  snprintf(sfile, sizeof sfile, "%s/settings.ini", dst);
  CHECK(stat(sfile, &sb) == 0 && sb.st_size > 10);

  /* 3. Tampered file -> exit 1 */
  fp = fopen(f1, "ab");
  CHECK(fp != NULL);
  fputc('X', fp);
  fclose(fp);
  snprintf(cmd, sizeof cmd,
           "/bin/sh '%s/tools/install/swat3port-install.sh' --yes --source '%s' --dest '%s' --manifest '%s' >/dev/null 2>&1",
           SWAT3_ROOT_DIR, src, bad, man);
  CHECK(run_cmd(cmd) == 1);

  snprintf(cmd, sizeof cmd, "rm -rf '%s'", tmp);
  (void)run_cmd(cmd);
  return 0;
}
