# REFERENCE-HARNESS — Original-Referenz-Captures (PAR-R1)

Status 2026-11-18: **Harness scaffolding steht und bootet das Original bis zum
CD-Key-Gate; Capture-Suite ist auf Key-Freigabe regressiert.** Alle unten
stehenden Befunde sind auf aio-rs live gemessen (Wine 10.0, Xvfb :99).

## 1. Ziel

Skriptbare Golden-Captures des Owner-Originals (`swat.exe`, GOG
*Tactical Game of the Year Edition* **2.1.0.0**, installiert unter
`/srv/storage/tmp/swat3-gog/game/app`) als Paritäts-Referenz für Shell-Screens,
Missionsstart-Frames (28 Missionen), HUD und Debrief — plus C-Vergleichstool
gegen Port-Renders.

**Captures sind private Owner-Daten:** sie liegen außerhalb des Repos
(default `/srv/storage/games/swat3-refcap/`) und dürfen nie committet oder in
Releases gepackt werden.

## 2. Setup (verifiziert)

```sh
# Xvfb :99 (1280x800x24) läuft als computer-use-Infrastruktur auf aio-rs.
export WINEPREFIX=/srv/storage/tmp/swat3-wine DISPLAY=:99
cd /srv/storage/tmp/swat3-gog/game/app
setsid bash -c 'wine explorer /desktop=swat,640x480 swat.exe > /tmp-boot.log 2>&1' &
```

- wine32:i386 + wine64 installiert; 32-bit `swat.exe` läuft im WOW64-Prefix.
- Virtueller Wine-Desktop 640x480: Spielflääche liegt im 1280x800-Root bei
  Offset **(320,160)**; Screenshots via `import -window root -crop 640x480+320+160`.
- `Swat.cfg` steht auf `res=640 480` — deterministische Capture-Auflösung.
- Kein WM auf :99 → Tastatur an Kindfenster geht über Fokus-Kinder nicht;
  Maus-Klicks auf Root-Koordinaten funktionieren. FürMessageBox-Kinder: direkt
  auf den Button klicken, nicht Enter senden.

## 3. CD-Key-Gate (aktueller Blocker)

Build 2.1.0.0 fragt beim Boot den **SWAT3-CD-Key** ab (In-Game-Dialog,
5-Gruppen-Entry-Widget, lokale Validierung; WON-Server seit 2008 tot):

- Registry `HKLM\Software\WON\CDKeys` (REGLEAF aus `Sierra.inf`) wird
  **nicht** als Prefill gelesen — auch nicht in der **WOW6432Node**-View,
  die die 32-bit exe tatsächlich sieht (Value-Namen `SWAT3`, `SWAT3TGOTY`,
  Varianten getestet; `strings swat.exe` kennt `SWAT3`, `Swat3Window`,
  aber kein erkennbares Lookup-Value).
- Der öffentliche universelle GOG/Steam-Key (5 Gruppen, in GOG-Foren/Steam-
  Diskussionen dokumentiert; bewusst hier nicht abgedruckt) wird von der
  lokalen Validierung **abgelehnt** („Invalid key value.“), sowohl mit Dashes
  getippt (Box 1 bei Root **(475,427)**) als auch ohne Dashes.
  Offene Hypothesen: 4-Zeichen-pro-Box-Autoadvance, exakte Kleinschreibung,
  oder der Key passt nur zu bestimmten Builds. GOG zeigt im Account **keinen**
  Serial an (`gameDetails` cdKey/serials leer).
- **Serverseitiger Lösungsweg (nächster Slice PAR-R1b):** GOG-Offline-Installer
  via lgogdownloader laden und mit `innoextract` die beiliegende **`swat3.reg`**
  ziehen (GOG-Forum: liegt im Installer/Install-Root, enthält den Key im
  exakten Registry-Format), importieren, `refcap probe` auf Menü-Erreichbarkeit.
- **Fallback (dokumentiert, Aufgabe):** Claw/Mac — Owner tippt den Jewel-Case-
  Key einmalig interaktiv in den Dialog (oder importiert seine swat3.reg);
  danach läuft die Capture-Suite unverändert.

## 4. Tools (`tools/`, C11, keine neuen Abhängigkeiten)

- **`refcap.c`** — Orchestrierer: `probe [n]` (Boot + n Screenshots, funktioniert
  ab jetzt, auch hinterm Key-Gate), `shell [walkfile]` (ohne Walkfile: Gate-
  Status-Captures, **Exit 3 = korrekt am Gate gestoppt**; mit Walkfile:
  datengetriebener Screen-Walk — Zeilen `<name> click x y | key KEY | wait ms
  | shot`, `@I@` = Missionsindex), `missions <first> <last> <walkfile>` (Walk
  pro Missionsindex), `cleanup` (stoppt ausschließlich Prozesse mit exakt
  unserem WINEPREFIX in `/proc/*/environ` UND wine/swat in der cmdline +
  `wineserver -k` auf den Harness-Prefix). Umask 0077 ab Start, Captures/Dir
  0600/0700, Vollheader-Validierung (Größe = 3·w·h, 8-bit-only). Walkfiles
  lassen sich mit `SWAT3_REF_DRY=1` ohne Spiel-Launch parsen/testen.
  Env-Overrides: `SWAT3_REF_{GAME,PREFIX,OUT,DISPLAY,DRY}`.
- **`refcmp.c`** — PPM(P6)-Komparator: `-t tol` (0..255, default 16), `-f
  maxfrac` ([0,1), NaN-sicher, default 2 %); Exit 0 PASS / 1 FAIL / 2 Usage;
  8-bit-P6-only (16-bit wird abgelehnt), Header-Kommentare erlaubt, exakt ein
  Whitespace-Byte nach maxval, maxval-Normalisierung; maxd/meand/over_tol-Report.
- Build: `gcc -O2 -Wall -Wextra -o refcap refcap.c` (beide warnungsfrei).

Kalibrierungs-Loop dieser Session (wiederholbar): Screenshot →
`convert -crop` → `tesseract` (5.5.0, installiert) für Dialog-Text, ASCII-
Render (`convert -resize 160x60 txt:` + Schwellwert-Chars) für Layout,
`compare -metric AE` für Zustandswechsel, Histogramm für Screen-Fingerprint.

## 5. Capture-Plan (nach Key-Freigabe)

1. **Shell-Screens:** Main-Menü, Career, Quick Mission, Custom Mission,
   Multiplayer, Options, Education, Credits (Klick-Walk, Koordinaten nach
   Menü-Erreichbarkeit neu messen).
2. **Missionen 1–28:** Custom-Mission-Liste per Pfeiltasten/Enter durchgehen,
   nach Load 2 Frames (Start + HUD nach 10 s), dann Esc→Abort ⇒ **Debrief
   (Fail)**-Screen als Debrief-Referenz.
3. Jeder Capture als PPM in `/srv/storage/games/swat3-refcap/`, Namensschema
   `shell-<nn>-<id>.ppm`, `mission-<nn>-{start,hud,debrief}.ppm`.
4. Vergleich: Port-Frame (aus `swat3port`-Screenshot-Pfad) → PPM → `refcmp`.

## 6. Prozesshygiene

`refcap cleanup` am Ende jeder Session — tötet **nur** Prozesse, deren
`/proc/*/environ` den Harness-WINEPREFIX trägt UND deren cmdline wine/swat
erwähnt, plus `wineserver -k` auf genau diesem Prefix. Niemals
`pkill -f swat.exe` (matcht die eigene Shell) und kein bare `pkill -x swat.exe`
(trifft Wine-Sessions anderer Prefixe). Xvfb :99 ist computer-use-
Infrastruktur und bleibt bestehen; Xvfb :47 gehört anderen Tasks.
