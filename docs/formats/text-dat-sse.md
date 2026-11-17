# Format Specification — `.dat` and `.sse` Structured Text (FMT-2)

## Overview
Configuration, mission rosters, weapon ballistics, officer rosters, command trees, and scenarios (`SWATDATA/Data/**/*.dat`, `Scenarios/*.sse`, `Campaigns/*.dat`, `Swat.cfg`) are ASCII text files with CRLF line endings and `//` line comments.

## Grammar Families
1. **Block-Table `.dat` Files (`maps.dat`, `guns.dat`, `ammodefs.dat`, `Items.dat`, `OFFICERS.DAT`, `UIOfficerLead.dat`, `MENU.DAT`):**
   - Named section header followed by `{ ... }` brace block.
   - Whitespace-delimited rows inside `{ ... }`; tuple fields wrapped in parentheses `(a,b,c)` and quoted strings `"..."` stay single tokens.
   - `$key` tokens resolve through `MenuStrings.dat` / `dialog.dat` string tables.
2. **Scenario `.sse` Files (`Scenarios/*.sse`):**
   - `Mission_Info { MapName <id> ShortName <ch> [FullDesc] <prose...> }` plus objective, entry, and suspect/hostage placement blocks.
3. **Key-Value `.cfg` (`Swat.cfg`):**
   - `key=value` lines (`res`, `sound`, `music`, `dialog`, `difficulty`, `invertmouse`, `brightness`).
