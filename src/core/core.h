/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat3port core: fixed-tick deterministic loop, settings, logging, math
 * (ARCHITECTURE.md). L0-1 skeleton: engine identity + component registry. */
#ifndef SWAT3_CORE_H
#define SWAT3_CORE_H

#include <stddef.h>

#define SWAT3_VERSION "0.7.0"

/* Engine version string ("major.minor.patch"). */
const char *swat3_version(void);

/* Component ids exactly as named in ARCHITECTURE.md, NULL-terminated. */
const char *const *swat3_components(void);

/* Registry size (number of src/ components; 11 at L0-1). */
size_t swat3_component_count(void);

/* Component id as listed in ARCHITECTURE.md / swat3_components(). */
const char *swat3_core_component(void);

#endif
