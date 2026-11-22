# Console and prompt files

The GOG core archive contains 85 `SWATDATA/ConFiles/*.con` members and one
archive-root `lmsdebrief.con`. The [PAR-R4 CON index](../plan/PAR-R4-DATA.md#con-files)
lists each member's prompt ID and active control and binding counts.

Directives occupy physical lines. Leading spaces and tabs are harmless.
Empty lines and lines starting with `#` or `//` are skipped. The reader
consumes the following directive layouts:

| Opcode | Arguments |
|---|---|
| `prompt` | Class, ID, background reference, origin x/y, width and height, followed by flags and optional fields such as music |
| `promptctrl` | Quoted control data starting with control type and a numeric header, followed by nested tuples and action operands |
| `mapkey` | Signed key token and quoted action |
| `run` | Script reference |

The tree of parenthesized fields in a control is type-specific.
For example, the Keymap text and textbutton controls carry a string
reference or binding identity. Tuples may nest and a number may
immediately follow a closing parenthesis. Semicolons inside quotes are
part of the payload. Quoted directives may also have a semicolon after the
closing quote.

`swat3_fmt_parse_con` returns an ordered directive stream with physical
line numbers and typed headers. Prompt class and ID, control type,
signed key token, and script path are exposed separately. The remaining
arguments preserve the nested control and action text for later binding.
Other opcodes retain their spelling and arguments. The reader produces
data only.

The owner test checks all 86 members against PAR-R4, including the
`Console.con` reference to `pcontrol.con`, 81 active Pcontrol bindings,
and 34, 44 and 46 controls in the move, weapons and miscellaneous Keymap
prompts respectively. The three prompts have zero mappings.

## Options, `Swat.cfg`, and Input Binding Mapping (`PAR-D17/D18`)

- **`Swat.cfg` -> `settings.ini` (`src/core/settings.{h,c}`):**
  `res=<w> <h>`, `blood`, `lightmaps`, `sound`, `music`, `dialog`,
  `shootgoodguys`, `difficulty`, `invertmouse`, and `brightness` map into
  `[video]`, `[audio]`, `[gameplay]`, and `[input]`, alongside `Options.con`
  controls (`46` `promptctrl` entries, including `officer_ai` and `suspect_ai`).
- **`Console.con` -> `Pcontrol.con` (`81` `mapkey`s, `src/input/input.{h,c}`):**
  `12` unmodifiable header bindings (`1..0`, `~` `showconsole`, `-PRTSCN`
  `screenshot`) precede `# These can be set by player`, followed by `69`
  player-modifiable bindings covering mouse buttons (`LMOUSE`/`RMOUSE`/`MMOUSE`),
  navigation (`UP/DOWN/LEFT/RIGHT`), mode keys (`NEXT`/`PRIOR`), team viewports
  (`INS`/`HOME`/`DEL`/`END`/`BSLASH`/`]`), and utilities (`F3..F9`).
- **`Keymap_{move,weapons,misc}.con` (`src/ui/ui.c`):**
  `TAB` in `SWAT3_UI_OPTIONS` toggles between Display/Controls and
  Audio/Gameplay; `TAB` in `SWAT3_UI_KEY_BINDINGS` filters by Move / Weapons /
  Misc categories, and `F10` applies retail `Pcontrol.con` key defaults.

## Console, Debug, and Prompt Editor Trace (`PAR-D26`)

- **Inbound reference trace across all 86 `.con` members and `MENU.DAT`:**
  - `Console.con` executes `run pcontrol.con` (`81` `mapkey`s), establishing
    both public runtime console bindings: `+~` (`showconsole`) and release-edge
    `-PRTSCN` (`screenshot`).
  - `debug.con` defines `8` `mapkey`s and `0` controls, with **0** inbound
    `run` or `MENU.DAT` references in the retail asset graph.
  - All twelve `edit_*.con` prompt definitions (`edit_button_props` `19`,
    `edit_confexit` `5`, `edit_container_props` `7`, `edit_edittext_props` `7`,
    `edit_newctrl` `11`, `edit_progress_props` `9`,
    `edit_pulldownmenu_props` `11`, `edit_semaphorebutton_props` `9`,
    `edit_sprite_props` `14`, `edit_text_props` `15`,
    `edit_textbutton_props` `9`, `edit_togglebutton_props` `7`) use `EPrompt`
    with `0` `mapkey`s and **0** inbound retail references.
- **Public runtime handling (`src/ui/console.{h,c}`, `src/ui/ui.{h,c}`, `src/main.c`):**
  - `+~` (`SDL_SCANCODE_GRAVE`, except during key-capture) toggles the POD
    runtime console overlay (`help`, `clear`, `status`, `screenshot`,
    `showconsole`, `mapkey`, and read-only `run <script.con>`).
  - `-PRTSCN` (`SDL_SCANCODE_PRINTSCREEN`) queues a lossless PNG frame dump
    strictly on key release (`swat3_ui_key_up`), saved via `swat3_write_png`.
- **Editor & debug scope (`D-006` / `D-009` / `PAR-OWN`):**
  - Developer `EPrompt` GUI property editing (`edit_*.con`) and state-mutating
    debug cheats (`debug.con`) remain out of scope / non-mutating so gameplay
    stays aligned with `D-006` and deterministic replay digests (`D-009`) stay
    invariant.
