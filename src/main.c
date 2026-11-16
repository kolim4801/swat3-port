/* SPDX-License-Identifier: GPL-3.0-or-later */
/* swat3port engine entry point — L0-1 skeleton: asset-free identity smoke.
 * The SDL2 window + fixed-tick loop land with L0-2 (platform/). */
#include <stdio.h>

#include "core/core.h"

int main(void)
{
  printf("swat3port %s\ncomponents:", swat3_version());
  for (const char *const *c = swat3_components(); *c; c++)
    printf(" %s", *c);
  putchar('\n');
  return 0;
}
