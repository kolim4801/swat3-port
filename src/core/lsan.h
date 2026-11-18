/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_LSAN_H
#define SWAT3_LSAN_H

/* Scope only calls into uninstrumented SDL/EGL that retain driver caches.
 * Never span engine allocations or a frame/tick: leak detection stays on. */
#if defined(__SANITIZE_ADDRESS__) || defined(SWAT3_LSAN)
#include <sanitizer/lsan_interface.h>
#include <stdio.h>
#include <stdlib.h>
#define swat3_lsan_external_begin() __lsan_disable()
#define swat3_lsan_external_end() __lsan_enable()
/* Call after engine teardown, before destroying SDL renderers/windows. Keep
 * detect_leaks enabled; only leak_check_at_exit may be disabled for GL tests. */
static inline void swat3_lsan_engine_check(const char *label)
{
  if (__lsan_do_recoverable_leak_check()) {
    fprintf(stderr, "%s: engine leak check failed\n", label);
    abort();
  }
  fprintf(stderr, "%s: engine leak check passed\n", label);
}
#else
#define swat3_lsan_external_begin() ((void)0)
#define swat3_lsan_external_end() ((void)0)
#define swat3_lsan_engine_check(label) ((void)(label))
#endif

#endif
