/* SPDX-License-Identifier: GPL-3.0-or-later */
/* console: pure POD runtime command console for public +~ (showconsole) and
 * -PRTSCN (screenshot) support, plus D-006 editor/debug trace guards. */
#ifndef SWAT3_UI_CONSOLE_H
#define SWAT3_UI_CONSOLE_H

#include <stddef.h>
#include <stdint.h>

struct swat3_canvas;
struct swat3_settings;
struct swat3_sim;

#define SWAT3_CONSOLE_INPUT_CAP 128
#define SWAT3_CONSOLE_LINES     12
#define SWAT3_CONSOLE_LINE_CAP  96

struct swat3_console {
  uint8_t open;
  uint8_t screenshot_requested;
  uint8_t suppress_next_grave;
  uint8_t input_len;
  uint8_t nlines;
  uint16_t screenshot_seq;
  char input[SWAT3_CONSOLE_INPUT_CAP];
  char lines[SWAT3_CONSOLE_LINES][SWAT3_CONSOLE_LINE_CAP];
};

void swat3_console_init(struct swat3_console *con);
void swat3_console_toggle(struct swat3_console *con);
void swat3_console_print(struct swat3_console *con, const char *line);
void swat3_console_backspace(struct swat3_console *con);
void swat3_console_text_input(struct swat3_console *con, const char *utf8_text);
int swat3_console_submit(struct swat3_console *con,
                         const struct swat3_sim *sim,
                         struct swat3_settings *settings,
                         const char *line_override);
void swat3_console_render(const struct swat3_console *con,
                          struct swat3_canvas *c);

#endif
