# Decisions (ADR log)

| ID | Date | Decision | Rationale / source |
|---|---|---|---|
| D-001 | 2026-11-17 | Clean-room native port, C11 + SDL2, family structure (isleforge/realmrun conventions), GPL-3.0 code / CC-BY-4.0 docs. | family consistency |
| D-002 | 2026-11-17 | **Parity baseline = owner's GOG "Tactical Game of the Year Edition" copy as shipped** (Elite Edition content incl. MP). Full feature parity is a hard L5 gate. | owner 2026-11-17: "keine Elemente fehlen, die SWAT 3 kann" |
| D-003 | 2026-11-17 | **Aim assist is an allowed addition**: input-mapping layer only, toggleable on/off in settings (strength level reserved, D-003a later). OFF ⇒ behavior identical to original mouse path; acceptance-tested. Default ON while controller is the active device. | owner 2026-11-17: "aim hilfe einbauen .. controller tun sich schwer mit zielen .. ein und ausschaltbar" |
| D-004 | 2026-11-17 | **Touch input for menus only.** No gameplay touch handlers exist. Controller support added; mouse+keyboard fully kept. | owner 2026-11-17: "touch is hier nicht möglich - nur für die menüs" |
| D-005 | 2026-11-17 | **Multiplayer is pure self-hosted**: in-process listen server, join by IP:port, LAN broadcast discovery. No master server, accounts, matchmaking or relays of ours. Internet play via user-run port-forward/VPN is out of engine scope. | owner 2026-11-17: "statt online multiplayer - reiner self hosted … mit ip adresse" |
| D-006 | 2026-11-17 | **Additions freeze:** nothing beyond controller support, aim assist, menus-touch without explicit owner approval. Feature requests get a BACKLOG entry + decision row first. | owner requirement R-2 |
| D-007 | 2026-11-17 | No Python anywhere (family rule). Installer core C11; POSIX sh thin wrapper only. | family AGENTS policy |
| D-008 | 2026-11-17 | Khadas VIM1S is the minimum hardware target; MASTER-PLAN §7 budgets are acceptance criteria and later regression gates. | owner: "möglichst ressourcenschonend", family rule |
| D-009 | 2026-11-17 | Deterministic fixed-tick sim from day one (seeded RNG, replay hashes in CI) — base for L5 lockstep MP and parity tests. | MP-ready + testability |
| D-010 | 2026-11-17 | Renderer: GLES2/3 first-class (Panfrost/Mali), software rasterizer fallback first-class behind one scene API; internal resolution 640x480/800x600-class with family scaling settings. | family rule + VIM1S |
| D-011 | 2026-11-17 | Spatial Awareness parity is defined by **measured behavioral envelopes** (SA-PROBES), not by extracted internal constants. | RE reality: constants may be unextractable; behavior parity is what matters |
| D-012 | 2026-11-17 | Planning pass done by GLM (off-peak) after astra planning runs were cancelled in-session; structure kept identical to the planned astra outline. | owner 2026-11-17: "mach solang glm in off peak zeit ist" |
| D-013 | 2026-11-22 | **PAR-D26 console/editor scope:** public `+~` (`showconsole`) and release-edge `-PRTSCN` (`screenshot`) runtime console commands are supported without mutating deterministic `swat3_sim` state (D-009); unreferenced `EPrompt` `edit_*.con` GUI editor prompts and `debug.con` cheats remain out of scope under D-006 pending PAR-OWN. | PAR-D26 audit (`docs/formats/shell-con.md`) |

## Speech asset generation for the original campaign

The build host renders the authored cue lists using FFmpeg with Flite or
the macOS voice synthesizer. Both tools produce ordinary 22.05 kHz mono WAV.
The VIM1S mixer plays the generated WAV clips from the game-data pack.
Linux voice generation uses the system FFmpeg and Flite packages and their
installed license files. macOS uses the voice synthesizer supplied by the OS. The same authoring workflow
produces a cue's caption and its spoken line.
