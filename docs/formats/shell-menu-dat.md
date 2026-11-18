# MENU.DAT element tree

Member `SWATDATA/Data/Global/MENU.DAT` in the owner's manifest-matched GOG
`Swatdata.res`. The root is `MenuInfo`. Its groups contain screens, variants,
and nested element blocks. The [PAR-R4 menu index](../plan/PAR-R4-MENU.md)
records 3,123 block occurrences, including 24 groups and 714 screen or
variant declarations. Repeated labels are independent declarations.

The declaration label and opening brace occupy separate logical lines.
Blank lines and `//` comments can intervene. Closing braces can carry an
inline comment. Physical line locators count CRLF as one line break.
A non-structural line is a record owned by its innermost block. Record
columns are separated by spaces or tabs. The block label determines the
record layout. Common layouts from the source's column headings are:

| Block | Columns in source order |
|---|---|
| Background | Art reference |
| Buttons | Name, sprite, frames, x, y, sound, flyby, down effect, optional extra |
| Sprites | Name, sprite, frames, x, y |
| TextBoxes / ScrollTextBoxes | Name, font, top/left/bottom/right, x, y, justification, text key |
| VariableTextBoxes / VariableScrollTextBoxes | Same through justification, then source/object pair |
| VariableSprites | Name, source/object pair, x, y |
| VariableFrameSprites | Name, sprite, frames, source/object pair, x, y |
| Movies / VariableMovies | Name, movie reference or source/object pair, x, y |
| VoiceOvers | Name, source/object pair, interruptible, delay |

`swat3_fmt_parse_menu` exposes ordered blocks and payload lines. Each block
has a parent index, an exclusive subtree end (also the index of the next
sibling if there is one), and a row span that includes descendants.
`nrows` counts direct records. The row's `block` identifies its owner.
`swat3_shell_next_word` iterates columns without a fixed column limit.
The reader preserves tokens such as `None` and resolves no routes or art
references. PAR-D16/H7 binds these records to the shell and PAR-R1c checks
screen reachability against the reference capture.

`shell_fmt_owner` checks the name, start, end, parent and direct record
count of every block against the PAR-R4 menu index.

```sh
export TMPDIR=/srv/storage/tmp
cmake -S . -B build -DSWAT3_TEST_GAMEDATA=/path/to/gog/install
cmake --build build --target test_shell_fmt
ctest --test-dir build -R '^shell_fmt' --output-on-failure
```

Set `SWAT3_TEST_GAMEDATA` to the directory containing `Swatdata.res`.
