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
prompts respectively. The three prompts have zero mappings. Input binding
and the rebinding UI are PAR-D17/D18; the Last Man Standing debrief is PAR-M6.
