/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "render/raster3d.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
#define CHECK_CLEAN(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); goto out; } } while (0)

/* Linker --wrap=malloc faults linker-wrapped malloc calls (encoder sites plus
 * static libc.a fdopen under -static; internal shared-libc allocations are not
 * wrapped on dynamic builds). */
void *__real_malloc(size_t size);
static unsigned fail_at, allocations;
static int counting, injected;
void *__wrap_malloc(size_t size)
{
  if (counting && ++allocations == fail_at) {
    injected = 1;
    return NULL;
  }
  return __real_malloc(size);
}

static int write_prior(const char *path, const char *prior, size_t n)
{
  FILE *f = fopen(path, "wb");
  if (!f) return -1;
  int ok = fwrite(prior, 1, n, f) == n;
  return fclose(f) == 0 && ok ? 0 : -1;
}

static int read_exact(const char *path, unsigned char *buf, size_t cap, size_t *out)
{
  FILE *f = fopen(path, "rb");
  if (!f) return -1;
  size_t n = fread(buf, 1, cap, f);
  int extra = fgetc(f);
  int err = ferror(f);
  int closed = fclose(f);
  if (err || closed != 0 || extra != EOF)
    return -1;
  *out = n;
  return 0;
}

static int dir_has_only(const char *dir, const char *only)
{
  DIR *d = opendir(dir);
  if (!d) return -1;
  int seen = 0, extra = 0, rerr = 0;
  for (;;) {
    errno = 0;
    struct dirent *de = readdir(d);
    if (!de) {
      if (errno != 0) rerr = 1;
      break;
    }
    if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
      continue;
    if (!strcmp(de->d_name, only))
      seen++;
    else
      extra++;
  }
  return closedir(d) == 0 && !rerr && seen == 1 && extra == 0 ? 0 : -1;
}

static int cleanup_dir(const char *dir)
{
  DIR *d = opendir(dir);
  if (!d) return -1;
  int bad = 0;
  for (;;) {
    errno = 0;
    struct dirent *de = readdir(d);
    if (!de) {
      if (errno != 0) bad = 1;
      break;
    }
    if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
      continue;
    char ent[1400];
    int n = snprintf(ent, sizeof ent, "%s/%s", dir, de->d_name);
    if (n <= 0 || (size_t)n >= sizeof ent || unlink(ent) != 0)
      bad = 1;
  }
  if (closedir(d) != 0) bad = 1;
  if (rmdir(dir) != 0) bad = 1;
  return bad ? -1 : 0;
}

static int run_stream_once(const char *spath, const uint32_t *px,
                           unsigned target, int *out_rc)
{
  char sbuf[512];
  FILE *fp = fopen(spath, "wb");
  if (!fp) return -1;
  if (setvbuf(fp, sbuf, _IOFBF, sizeof sbuf) != 0) {
    fclose(fp);
    return -1;
  }
  allocations = 0;
  fail_at = target;
  injected = 0;
  counting = 1;
  int rc = swat3_write_png_stream(fp, px, 1, 1);
  counting = 0;
  fail_at = 0;
  if (fclose(fp) != 0 && rc == 0)
    rc = -1;
  *out_rc = rc;
  return 0;
}

int main(void)
{
  char dir[1024], path[1040], spath[1048];
  int dlen = snprintf(dir, sizeof dir, "%s/swat3-png-dir-XXXXXX",
                      getenv("TMPDIR") ? getenv("TMPDIR") : ".");
  CHECK(dlen > 0 && (size_t)dlen < sizeof dir && mkdtemp(dir));

  int status = 1;
  int plen = snprintf(path, sizeof path, "%s/cap.png", dir);
  int slen = snprintf(spath, sizeof spath, "%s/stream.png", dir);
  CHECK_CLEAN(plen > 0 && (size_t)plen < sizeof path &&
              slen > 0 && (size_t)slen < sizeof spath);

  uint32_t pixel = 0x123456ffu;
  unsigned char want_png[256], got_png[256];
  size_t want_len = 0, got_len = 0;
  static const unsigned char want_hdr[8] = {0x89,'P','N','G',0x0d,0x0a,0x1a,0x0a};
  static const unsigned char want_end[8] = {'I','E','N','D',0xae,0x42,0x60,0x82};

  /* Part A: pre-buffered stream encoding — every wrapped malloc is strictly
   * an encoder allocation (zbuf + IHDR/IDAT/IEND) and must reject fatally. */
  int wrc = 0;
  CHECK_CLEAN(!run_stream_once(spath, &pixel, 0, &wrc) && !wrc);
  unsigned stream_total = allocations;
  CHECK_CLEAN(stream_total >= 4 && stream_total <= 16);
  CHECK_CLEAN(!read_exact(spath, want_png, sizeof want_png, &want_len) &&
              want_len >= 33 && want_len < sizeof want_png);
  CHECK_CLEAN(!memcmp(want_png, want_hdr, 8) &&
              !memcmp(want_png + want_len - 8, want_end, 8));
  for (unsigned i = 1; i <= stream_total; i++)
    CHECK_CLEAN(!run_stream_once(spath, &pixel, i, &wrc) && injected && wrc == -1);
  CHECK_CLEAN(!run_stream_once(spath, &pixel, stream_total + 1, &wrc) &&
              !wrc && !injected &&
              !read_exact(spath, got_png, sizeof got_png, &got_len) &&
              got_len == want_len && !memcmp(got_png, want_png, want_len));
  CHECK_CLEAN(!unlink(spath));

  /* Part B: atomic path replacement — i == 1 (pending buffer) must fail -1;
   * subsequent libc allocations may either fail (-1 keeping prior) or recover. */
  allocations = 0;
  fail_at = 0;
  injected = 0;
  counting = 1;
  wrc = swat3_write_png(path, &pixel, 1, 1);
  counting = 0;
  CHECK_CLEAN(!wrc);
  unsigned total = allocations;
  CHECK_CLEAN(total >= stream_total + 1 && total <= 32);
  CHECK_CLEAN(!dir_has_only(dir, "cap.png") &&
              !read_exact(path, got_png, sizeof got_png, &got_len) &&
              got_len == want_len && !memcmp(got_png, want_png, want_len));

  const char prior[] = "previous capture";
  CHECK_CLEAN(!write_prior(path, prior, sizeof prior));

  for (unsigned i = 1; i <= total; i++) {
    allocations = 0;
    fail_at = i;
    injected = 0;
    counting = 1;
    int rc = swat3_write_png(path, &pixel, 1, 1);
    counting = 0;
    fail_at = 0;
    CHECK_CLEAN(injected && !dir_has_only(dir, "cap.png"));
    /* Allocation 1 (pending buffer) and the trailing stream_total encoder sites
     * must all fail atomically; middle libc-internal sites may either fail or recover. */
    if (i == 1 || i > total - stream_total)
      CHECK_CLEAN(rc == -1);
    if (rc == -1) {
      CHECK_CLEAN(!read_exact(path, got_png, sizeof got_png, &got_len) &&
                  got_len == sizeof prior && !memcmp(got_png, prior, sizeof prior));
    } else {
      CHECK_CLEAN(rc == 0 &&
                  !read_exact(path, got_png, sizeof got_png, &got_len) &&
                  got_len == want_len && !memcmp(got_png, want_png, want_len));
      CHECK_CLEAN(!write_prior(path, prior, sizeof prior));
    }
  }

  allocations = 0;
  fail_at = total + 1;
  injected = 0;
  counting = 1;
  wrc = swat3_write_png(path, &pixel, 1, 1);
  counting = 0;
  fail_at = 0;
  CHECK_CLEAN(!wrc && !injected && !dir_has_only(dir, "cap.png") &&
              !read_exact(path, got_png, sizeof got_png, &got_len) &&
              got_len == want_len && !memcmp(got_png, want_png, want_len));
  status = 0;

out:
  counting = 0;
  fail_at = 0;
  if (cleanup_dir(dir) != 0)
    status = 1;
  return status;
}
