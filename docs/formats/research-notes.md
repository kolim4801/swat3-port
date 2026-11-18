# Community RE Survey — research notes (FMT-0 / L1-0)

Survey date: **2026-11-17**. Task: `MASTER-PLAN.md` §1.3 (FMT-0), checklist L1-0.

**Correction from parity follow-up, 2026-11-17:** the original “no format
documentation” conclusion below was too broad. [furrycat documents GSM](https://swat3.furrycat.net/gsm/gsm.html)
and describes GSA in the [animation tooling reference](https://swat3.furrycat.net/gsm/gsmhacking.html).
These are format authorities, not a full SWAT 3 decompilation. Repeated web and
GitHub-specific searches did not identify a credible complete SWAT 3 port/decomp
repository. This is a search result, not proof none exists. Only factual format
notes were used; no community code or game assets were imported. See
[model corrections](model-gsm-gsa.md) and [parity findings](parity-20261117.md).

**Rules (binding):** this file contains *facts and links only* — names, dates, versions,
URLs, licences — written in our own words from public sources. Nothing copied from game
data, community tools, or decompiler output (AGENTS rule 1 / clean-room discipline,
LEGAL §4). Where a community claim later conflicts with our own first-hand RE, our RE
wins and this file gets a correction note.

---

## 0. Executive findings

1. **No prior art:** no open-source port, decompilation, or format-documentation project
   for SWAT 3 was found anywhere (GitHub/web searches, 2026-11-17). Our clean-room RE
   starts from zero; no collision risk with an existing project.
2. **Plan correction — SEF is not SWAT 3:** the **SEF ("SWAT: Elite Force")** mod named
   in MASTER-PLAN §1.3 is a total-conversion mod for **SWAT 4: The Stetchkov
   Syndicate** (author eezstreet; GitHub `eezstreet/SWATEliteForce`; ModDB page; GOG
   lists it as a one-click mod *for SWAT 4*). It is explicitly *inspired by* SWAT 3,
   but it is not part of the SWAT 3 mod ecosystem. MASTER-PLAN §1.3 has been corrected.
   SWAT 3's actual ecosystem is documented in §4 below.
3. **Official mod support existed** (toolchain + released level sources), so a large
   part of the format surface was community-known by tool name even though **no public
   binary-format specifications exist** — exact structures must be derived by our own
   RE from the owner's copy (L1-2 … L1-9).
4. **Format inventory from community tooling** (§3): `.SCN` scenarios, `GSM`
   characters/models/skins, `.CMP` compressed audio, TGA textures, Worldcraft
   `RMF`/`MAP` level sources, "cellgroup" data (engine is cell-and-portal — corroborates
   the SA/portal-graph workstream), `missiondialog.dat`, mission objective files.
5. **Multiplayer:** community evidence points to DirectPlay-era networking (optional
   Windows "DirectPlay" legacy feature required by community fixes; GameRanger LAN
   emulation as the standard workaround). Official online servers are dead (community
   FAQ: 2008-11-01). A **10-man play / 10-man career** data point contradicts the
   plan's "up to 5 players" assumption → recorded against **OPEN-005**.

## 1. Editions & versions (public facts)

| Edition | Date | Content |
|---|---|---|
| Close Quarters Battle (base) | 1999-11-23 (NA) | 16-mission campaign, SP only |
| Elite Edition | 2000-10-06 | = v1.6 patch content: multiplayer (deathmatch, team DM, co-op through the SP missions), new modes/missions. Date per Wikipedia; other sources (and the plan draft, MASTER-PLAN §1.1) say 2001 — **unresolved**, confirm from the owner's copy (OPEN-001) |
| Tactical Game of the Year (GOTY/TGOTY) | 2001-10-10 | = v2.0: additional missions; "Advanced Tactics CD" (Blackwater training footage); GOG release bundles manuals (base + expansion), wallpapers, footage |

- Developer: **Sierra Northwest** (not Yosemite); producer Rod Fung; ~20 devs, from
  May 1997; motion capture + LAPD SWAT consultation (incl. Daryl Gates).
- Engine: custom, uses **"cell and portal" technology** for environment simulation
  (Wikipedia) — matches the community "cellgroups" tooling (§3) and our SA/portal RE
  plans (§5 of the MASTER-PLAN).
- A Dreamcast port was planned for 2000 and cancelled.
- CQB owners reached Elite content via the free 1.6 multiplayer upgrade; a 2.0-era
  official "Missions Update" fixed four missions (Whitman Airport, Abandoned, Library,
  Post Office) for **10-man play** and multiple entry points, and added a **10-man
  career** (sierrahelp) — see §5 / OPEN-005.
- GOG product page: `gog.com/en/game/swat_3_tactical_game_of_the_year_edition`.

Sources: Wikipedia "SWAT 3: Close Quarters Battle"; sierrahelp.com SWAT 3 addons page;
GOG store page (all accessed 2026-11-17; URLs in §9).

## 2. Official mod support & toolkit (Sierra-shipped)

From sierrahelp.com (official addons mirror), all downloads ZIP:

- **Scenario Editor** (GOTY, 7.56 MB) — creates *scenarios* (sets of characters +
  objectives) for existing missions; "experienced users only".
- **Worldcraft v3.3** (16.2 MB) — the level-building tool; community level work is
  based on Worldcraft `RMF`/`MAP` sources (swat3reunited hosts a source-file category).
- **Sound Compression Utility** (460 KB) — compresses `.WAV` → **`.CMP`** "for faster
  in-game access" (official statement of the audio-compression format pairing).
- **Elite Edition ModHQ FAQ** (1.44 MB) — official doc on how to build mods.
- **Mod packaging/install model:** ZIP archives are placed (not extracted) into the
  game's `Mods/` folder (default `C:\Sierra\Swat3\Mods`), enabled via the **Mod
  Selector** shortcut.
- Official free missions were shipped the same way (e.g. Civil Unrest, released
  2001-10-10; Abandoned 2.0; Airport; Hollywood Hills; Subway; …).

## 3. Format inventory indicated by community tooling

No public binary specifications were found for any of these — the table records *what
exists* (tool evidence), not how the bytes are laid out. Deriving the structures is our
L1-2 … L1-9 work against the owner's copy.

| Artefact | Community-observed role | Evidence (tool, author) |
|---|---|---|
| `.SCN` | scenario/mission files (characters + objectives) | SCN Hacking Tool v0.11 ([furrycat]); SCNEDIT v0.4.1 (AlienAbducter); "Scenario Editor Patch v1.0 debugged" (Copy-Cat) |
| `GSM` | character/model files incl. skins | GSM Hacking Tool v3.1.51 ([furrycat]); G-Skin Viewer v1.13 ([furrycat]) |
| `.CMP` | compressed audio (paired with `.WAV`) | official Sound Compression Utility (§2) |
| TGA | textures | TGA Tool 3 (Martin Wright); Wally (TY & Neal White III) — generic tools |
| `RMF`/`MAP` | Worldcraft level sources | swat3reunited "RMF and MAP files" download category |
| "cellgroups" data | per-level cell/portal partitioning export | Cellgroups Exporter (Slippery_Jim) |
| `missiondialog.dat` | mission dialog data (editable) | ModDB SWAT 3 tutorials |
| mission objective files | objectives for custom maps | Mission Objectives Editor v1.0b (ModDB) |
| `Ferry vAlpha` (Beckett) | early-alpha mission tool, purpose unconfirmed | swat3reunited listing |
| Mission Locator v2.5 (Mursey) | locates installed missions | swat3reunited listing |

Implication for the port: the install tree walk (L1-1) should expect at least
SCN / GSM / CMP / TGA / Worldcraft-derived level data / cellgroup-style portal data /
dialog & objective data; the mods directory is a ZIP-on-top overlay enabled per-mod.

## 4. Community hubs & ecosystem

Active (2026-11-17):

- **swat3lastresort.org** — forums (incl. *map construction* with a browser-based
  SWAT 3 map-viewer project, implying community level-format knowledge; thread
  currently 404 when fetched anonymously — follow up at L1-6), SWAT 3 FAQ,
  multiplayer/how-to guides, "Last Resort" community mod/launcher.
- **swat3reunited.com** — download archive (12 mapping/modding tools, see §3) + forums
  with a "Reverse Engineering" thread (Nov 2024).
- **GameBanana** (game id 17215) and **ModDB** (`moddb.com/games/swat-3`) — mods,
  tutorials, tool downloads.
- **Steam Community** — SWAT 3 guides/discussions (startup fixes, mod hunting).
- **induktio.net/swat3** — secondary mirror of mapping tools (SCN tools, TGA tools).

Historical / defunct:

- **10-david.com** — the major SWAT 3 fan/mod site (named after Lt. Seecamp's in-game
  callsign); offline, recoverable via the Wayback Machine; old mods are being
  re-collected from it by fans (Steam threads, e.g. FAMAS Pack hunt, Aug 2024).
- **hot-swat-mods** — defunct mod host (same Wayback situation).
- **swat3.furrycat.net** / **swat3.furryclan.net** — furrycat's mod/tool pages; TLS
  certs expired at survey date (content mirrored at swat3reunited). furrycat was
  described by the community as "Swat 3's pure research scientist".

Not SWAT 3 (for the record): **SWAT: Elite Force (SEF)** — SWAT 4: TSS total
conversion by eezstreet, inspired by SWAT 3; GitHub `eezstreet/SWATEliteForce`,
ModDB `mods/swat-elite-force`, GOG one-click mod; spin-offs like `EFdee-BTLA/SEF_BTLA`.
Useful later only as *behavioural inspiration* references for SWAT-4-era features —
different engine (UE2), different formats, out of parity scope for this repo.

## 5. Multiplayer & networking observations (input for L5 / D-005)

- 1.6 added deathmatch, team deathmatch and co-op through the SP missions
  (Wikipedia); GOTY shipped five bonus maps (GameFAQs multiplayer guide).
- **DirectPlay indicators (not yet verified against the binary):** community startup
  fixes require the optional Windows *DirectPlay* legacy feature for SWAT 3, and
  GameRanger (LAN/DirectPlay emulator) is the recommended way to play online today.
  Treat as strong hint; confirm from the exe imports / loopback captures in L5. Our
  own MP is native self-hosted (D-005) and will not depend on DirectPlay.
- Official online servers were shut down permanently after Activision acquired Sierra
  (Wikipedia); the community FAQ dates the server stop to **2008-11-01**.
- Current play = true LAN or VPN/LAN emulators: GameRanger, ZeroTier, Radmin/Hamachi
  (Tunngle defunct).
- **Player-count data point for OPEN-005:** the official 2.0-era Missions Update
  explicitly fixes missions for **10-man play** and adds a **10-man career**
  (sierrahelp). This contradicts the plan's working assumption "up to 5 players" —
  resolve from the owner's copy/in-game menus before freezing the MP mode list.

## 6. Prior art / adjacent projects (checked 2026-11-17)

- **No SWAT 3 port/decomp/format-doc project exists** (GitHub + web) — negative
  finding, the key clean-room fact.
- **GameExtractor** (`wattostudios/GameExtractor`, Java, GPLv2 core / paid "full"
  version): third-party summaries claim SWAT 3 [PC] archive support, but a scan of the
  public master tree found no SWAT-named plugin → **unverified**; even if confirmed:
  wrong language and licence for us — reference only, never vendored.
- **Browser map viewer** (swat3lastresort map-construction forum) — community
  knowledge of the level format is implied; no source repo found yet.
- **dxwrapper** (`elishacloud/dxwrapper` issue #283) — Direct3D compat fixes tested
  against SWAT 3; useful later as a behavioural reference for D3D6/7-era quirks.
- **REWise** (Codeberg) — Wise-installer extractor that lists SWAT 3: Elite Edition
  setup files among its test cases; relevant precedent for installer handling only.
  Our GOG installer path stays C11/isleforge-style (OWN-1, OPEN-001).

## 7. Licences & reuse rules

- Community tools listed above: freeware, **closed-source binaries, no published
  sources** → nothing legally or technically reusable in-repo; we never run them
  against repo data; their existence only steers the RE inventory (§3).
- Wikipedia / PCGamingWiki content: CC BY-SA — we cite links and facts, never text.
- GameExtractor: GPLv2 (core) / proprietary (full) — exclude from the build path.
- This document itself: our own words, facts + URLs only (LEGAL §4 compliant).

## 8. Feed into the plan

- MASTER-PLAN §1.3: corrected (SEF → SWAT 4 mod; SWAT 3 hubs listed here).
- OPEN-005: register the 10-man data point (§5).
- OPEN-001/002/003/004/006/007: no public sources found; unchanged, need the owner
  copy.
- L1-1 install-tree walk: use §3 as the initial checklist of expected artefacts.
- L1-6 (levels/portals): chase the Last Resort map-viewer thread for community
  level-format pointers before starting Ghidra work.

## 9. Sources (accessed 2026-11-17)

- Wikipedia: <https://en.wikipedia.org/wiki/SWAT_3:_Close_Quarters_Battle>
- sierrahelp addons: <https://sierrahelp.com/Misc/SWAT3Addons.html>
- GOG product: <https://www.gog.com/en/game/swat_3_tactical_game_of_the_year_edition>
- SWAT 3 Reunited tools list: <http://www.swat3reunited.com/download.php?list.10>
- SWAT 3 Reunited RE thread: <https://swat3reunited.com/e107_plugins/forum/forum_viewtopic.php?189>
- SWAT 3 Last Resort: <https://www.swat3lastresort.org/> (FAQ, forums)
- PCGamingWiki: <https://www.pcgamingwiki.com/wiki/SWAT_3:_Close_Quarters_Battle> (fetch blocked 403; cited via search summaries — re-verify before relying on details)
- ModDB SWAT 3: <https://www.moddb.com/games/swat-3> (tutorials incl. `missiondialog.dat`, Mission Objectives Editor v1.0b, furrycat's modding tutorials)
- GameBanana SWAT 3: <https://gamebanana.com/games/17215>
- SEF (SWAT 4, for the correction): <https://www.moddb.com/mods/swat-elite-force>,
  <https://github.com/eezstreet/SWATEliteForce>,
  <https://github.com/EFdee-BTLA/SEF_BTLA>,
  <https://www.gog.com/en/game/swat_elite_force>
- GameExtractor: <https://github.com/wattostudios/GameExtractor>
- dxwrapper: <https://github.com/elishacloud/dxwrapper/issues/283>
- Steam Community startup guide (DirectPlay legacy feature):
  <https://steamcommunity.com/sharedfiles/filedetails/?id=909079783>
- GameFAQs multiplayer guide:
  <https://gamefaqs.gamespot.com/pc/198868-swat-3-close-quarters-battle/faqs/36806>
- furrycat (historical): <http://swat3.furrycat.net/mods.html>,
  <http://swat3.furryclan.net/downloads.html> (TLS expired; mirrored via swat3reunited)
- induktio mirror: <http://induktio.net/swat3/Mapping.html>
