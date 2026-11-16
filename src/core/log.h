/* SPDX-License-Identifier: GPL-3.0-or-later */
/* core/logging: level-filtered stderr logger with monotonic timestamps.
 * Pure core — no SDL dependency (sim layers never log inside a tick). */
#ifndef SWAT3_LOG_H
#define SWAT3_LOG_H

enum swat3_log_level {
  SWAT3_LOG_TRACE = 0,
  SWAT3_LOG_DEBUG = 1,
  SWAT3_LOG_INFO  = 2,
  SWAT3_LOG_WARN  = 3,
  SWAT3_LOG_ERROR = 4
};

/* Minimum level that is emitted (default: SWAT3_LOG_INFO). */
void swat3_log_set_level(enum swat3_log_level lvl);
enum swat3_log_level swat3_log_level(void);

/* "[  12.345] WARN  [platform] message" — timestamp is CLOCK_MONOTONIC. */
void swat3_log(enum swat3_log_level lvl, const char *mod, const char *fmt, ...)
#if defined(__GNUC__)
  __attribute__((format(printf, 3, 4)))
#endif
  ;

#endif
