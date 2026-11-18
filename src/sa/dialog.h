/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_DIALOG_H
#define SWAT3_DIALOG_H
#include <stddef.h>

/* Runtime metadata only. No voice text or assets are compiled into the port. */
struct swat3_dialog_cue {
  char noun[32], verb[32], variant[32], wave[12], text[512];
  char speaker[32], delivery[16];
  /* Presentation transport failure: no retry until mission/reset reload. */
  int failed;
};
struct swat3_dialog_instruction {
  size_t after_cue; /* Zero-based waveform index, in source order. */
  char noun[32], verb[32], variant[32];
};
struct swat3_dialog {
  struct swat3_dialog_cue *cues;
  size_t count;
  struct swat3_dialog_instruction *instructions;
  size_t ninstructions;
};
int swat3_dialog_parse(const char *text, size_t len, struct swat3_dialog *out);
void swat3_dialog_free(struct swat3_dialog *dialog);
int swat3_dialog_matches(const struct swat3_dialog_cue *cue,
                          const char *noun, const char *verb, const char *variant);
#endif
