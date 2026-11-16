/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/logging (L0-2): single-file stderr logger, monotonic timestamp,
 * compile-time-free runtime level filter. */
#define _POSIX_C_SOURCE 199309L

#include "core/log.h"

#include <stdarg.h>
#include <stdio.h>
#include <time.h>

static enum swat3_log_level g_level = SWAT3_LOG_INFO;
static const char *const g_names[] = {
  "TRACE", "DEBUG", "INFO ", "WARN ", "ERROR"
};

void swat3_log_set_level(enum swat3_log_level lvl)
{
  if ((unsigned)lvl <= SWAT3_LOG_ERROR)
    g_level = lvl;
}

enum swat3_log_level swat3_log_level(void)
{
  return g_level;
}

void swat3_log(enum swat3_log_level lvl, const char *mod, const char *fmt, ...)
{
  if ((unsigned)lvl > SWAT3_LOG_ERROR || lvl < g_level)
    return;

  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  double t = (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;

  fprintf(stderr, "[%10.3f] %s [%s] ", t, g_names[lvl], mod);
  va_list ap;
  va_start(ap, fmt);
  vfprintf(stderr, fmt, ap);
  va_end(ap);
  fputc('\n', stderr);
}
