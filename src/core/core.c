/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat3port core (L0-1 skeleton): engine identity + component registry.
 * Loop, settings, logging and math arrive with L0-2+. */
#include "core/core.h"

/* Canonical component order — must mirror SWAT3_COMPONENTS in CMakeLists.txt
 * and the tree in ARCHITECTURE.md (guarded by tests/test_components.c). */
static const char *const g_components[] = {
  "core", "vfs", "fmt", "render", "sim", "ai", "sa",
  "ui", "input", "net", "platform", NULL,
};

const char *swat3_version(void)
{
  return SWAT3_VERSION;
}

const char *const *swat3_components(void)
{
  return g_components;
}

size_t swat3_component_count(void)
{
  size_t n = 0;
  while (g_components[n])
    n++;
  return n;
}

const char *swat3_core_component(void)
{
  return "core";
}
