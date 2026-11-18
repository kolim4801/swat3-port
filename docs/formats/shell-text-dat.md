# Shell string tables and credits

The GOG core archive contains `SWATDATA/Data/Global/MenuStrings.dat`,
root `strings.dat`, and `SWATDATA/Data/Global/credits.dat`.

## String tables

Both string tables use a `Strings` brace block. A single-line record has a
key followed by the remainder of the line as its value. Spaces and tabs
at the value boundary are discarded. A whitespace-delimited `//` starts a
comment outside multiline values. The reader preserves internal spacing,
backslashes, and original text bytes.

A standalone `[key]` introduces a multiline value. The next standalone
`[End]` (ASCII case-insensitive, ignoring surrounding horizontal
whitespace) closes it. Other bracket-prefixed lines, empty lines and
comment-looking lines inside the value are text. Physical line breaks
normalize to LF between content lines. The literal backslash-plus-n
sequence is retained for the consumer.

`swat3_fmt_parse_shell_strings` retains record order and 1-based start and
end lines. Lookup compares keys case-insensitively using ASCII and returns
the first match. Both `Loading_default` records in root `strings.dat`
have the same value. A missing lookup returns NULL. The separate resolve
function formats the missing-key placeholder described by the source
comments as the requested key followed by ` not found`.

`shell_fmt_owner` checks 607 MenuStrings sections and 501 MenuStrings
labels, plus all 1,114 global records, against the
[PAR-R4 text index](../plan/PAR-R4-DATA.md#text-tables). PAR-D25 covers
runtime lookup, display, and mod overrides.

## credits.dat

This is a line stream. A leading `[` introduces a heading and appears
without a matching bracket. Other nonempty lines are text, including
addresses and names. Empty or horizontal-whitespace-only lines represent
vertical spacing. `swat3_fmt_parse_credits` preserves line order and blank
lines, trims horizontal edges and removes the heading prefix. The owner
test checks 299 lines with 43 headings and 169 text lines. PAR-D16/H7 owns
credit-screen routing and presentation.
