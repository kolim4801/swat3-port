/* refcap.c — original-reference capture orchestrator for the owner's GOG
 * `swat.exe` 2.1.0.0 (PAR-R1). Clean-room safe: this tool only *runs* the
 * owner's original binary under Wine and records screenshots; nothing from
 * the binary or its assets enters the repository.
 *
 * Captures are written OUTSIDE the repo (default /srv/storage/games/swat3-refcap)
 * — golden captures are private owner data and must never be committed or
 * shipped in a release. The process umask is tightened to 0077 at start so
 * captures are created private; any chmod hardening failure fails the step.
 *
 * Build:  gcc -O2 -Wall -Wextra -o refcap refcap.c
 * Usage:  refcap <mode> [args]
 *   probe   [n]           boot the game, grab n screenshots (default 6) at 5 s
 *                         intervals — works even while the CD-key dialog
 *                         blocks the shell (the dialog is capture shell-cdkey).
 *   shell   [walkfile]    without walkfile: capture the gate state, exit 3
 *                         (documented gate, docs/REFERENCE-HARNESS.md §3).
 *                         With walkfile: data-driven screen walk — each line:
 *                           <name> click <x> <y> | <name> key <KEYSYM> |
 *                           <name> wait <ms>                  (no capture)
 *                           <name> shot                       (capture only)
 *                         click/key auto-capture after the action; `@I@` in
 *                         names expands to the mission index (missions mode).
 *   missions <first> <last> <walkfile>   run the walkfile once per mission
 *                         index with @I@ = index; without walkfile exit 3.
 *   cleanup               stop wine processes of the harness prefix ONLY.
 *
 * Env: SWAT3_REF_{GAME,PREFIX,OUT,DISPLAY}; SWAT3_REF_DRY=1 parses and prints
 * the walk without launching/clicking (smoke-testing walkfiles).
 *
 * Exit codes: 0 ok; 1 runtime failure; 2 usage; 3 documented CD-key gate.
 *
 * Layout (measured 2026-11-18, Xvfb :99 1280x800, wine virtual desktop
 * 640x480): game surface at root offset (320,160). CD-key dialog first entry
 * box at root (475,427).
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GAME_DFLT   "/srv/storage/tmp/swat3-gog/game/app"
#define PREFIX_DFLT "/srv/storage/tmp/swat3-wine"
#define OUT_DFLT    "/srv/storage/games/swat3-refcap"
#define DISP_DFLT   ":99"

/* Root-space UI coordinates measured in this session (Xvfb 1280x800). */
#define GAME_X0 320
#define GAME_Y0 160
#define CDKEY_BOX1_X 475
#define CDKEY_BOX1_Y 427

static const char *env_or(const char *name, const char *dflt)
{
    const char *v = getenv(name);
    return (v && *v) ? v : dflt;
}

static int dry_run(void) { const char *v = getenv("SWAT3_REF_DRY"); return v && *v && *v != '0'; }

/* POSIX-correct single-quote escaping: 'foo'bar' -> 'foo'\''bar'. */
static const char *sq(const char *s, char *buf, size_t bufsz)
{
    size_t o = 0;
    if (bufsz < 3) { buf[0] = '\0'; return buf; }
    buf[o++] = '\'';
    for (size_t i = 0; s[i] && o + 5 < bufsz; i++) {
        if (s[i] == '\'') { buf[o++] = '\''; buf[o++] = '\\'; buf[o++] = '\''; buf[o++] = '\''; }
        else buf[o++] = s[i];
    }
    buf[o++] = '\'';
    buf[o] = '\0';
    return buf;
}

static int run(const char *fmt, ...)
{
    char cmd[16384];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(cmd, sizeof(cmd), fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= sizeof(cmd)) {
        fprintf(stderr, "refcap: internal: command truncated\n");
        return -1;
    }
    printf("[refcap] %s\n", cmd);
    fflush(stdout);
    if (dry_run()) return 0;
    return system(cmd);
}

/* Validate a complete 8-bit P6 PPM: parses the header (comments allowed),
 * requires exactly one whitespace byte after maxval, maxval <= 255, and the
 * file size to match 3*w*h — a truncated or 16-bit capture is NOT a usable
 * reference frame. Returns header length (pixel data offset) or -1. */
static long ppm_validate(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char buf[256];
    size_t got = fread(buf, 1, sizeof(buf) - 1, f);
    buf[got] = '\0';
    if (got < 8 || buf[0] != 'P' || buf[1] != '6') { fclose(f); return -1; }
    int w = 0, h = 0, maxv = 0;
    long off = 2;
    int fields = 0;
    while (fields < 3) {
        while (buf[off] == ' ' || buf[off] == '\t' || buf[off] == '\r' ||
               buf[off] == '\n' || buf[off] == '#') {
            if (buf[off] == '#')
                while (off < (long)got && buf[off] != '\n') off++;
            off++;
            if (off >= (long)got) { fclose(f); return -1; }
        }
        char *end;
        long v = strtol(buf + off, &end, 10);
        if (end == buf + off) { fclose(f); return -1; }
        if (fields == 0) w = (int)v; else if (fields == 1) h = (int)v; else maxv = (int)v;
        off = end - buf;
        fields++;
    }
    if (w <= 0 || h <= 0 || maxv <= 0 || maxv > 255) { fclose(f); return -1; }
    off++; /* exactly one whitespace byte after maxval */
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fclose(f);
    if (size != off + 3L * w * h) return -1;
    return off;
}

/* Capture the game surface from the actual wine desktop window geometry (not
 * a fixed root rectangle): the 640x480 game area is centered inside the
 * desktop window, so a moved/resized window still yields the right pixels.
 * Refuses when the window is absent; validates the full PPM afterwards. */
static int capture(const char *out, const char *name)
{
    char ppm[1024], eq_disp[256], eq_ppm[2048];
    snprintf(ppm, sizeof(ppm), "%s/%s.ppm", out, name);
    sq(env_or("SWAT3_REF_DISPLAY", DISP_DFLT), eq_disp, sizeof(eq_disp));
    char geo[2048];
    snprintf(geo, sizeof(geo),
             "export DISPLAY=%s; "
             "xdotool search --name 'swat - Wine Desktop' >/dev/null 2>&1 && "
             "xdotool search --name 'swat - Wine Desktop' | head -1 | "
             "xargs -r xdotool getwindowgeometry --shell 2>/dev/null | "
             "awk '/^(WINDOW|X|Y|WIDTH|HEIGHT)=/{printf \"%%s \", $0} END{print \"\"}'",
             eq_disp);
    if (dry_run()) {
        printf("[refcap] geo-probe %s\n", geo);
    } else {
        FILE *gp = popen(geo, "r");
        if (!gp) return -1;
        char gline[512] = "";
        if (!fgets(gline, sizeof(gline), gp)) gline[0] = '\0';
        int st = pclose(gp);
        long win = 0, x = 0, y = 0, w = 0, h = 0;
        if (st != 0 ||
            sscanf(gline, "WINDOW=%ld X=%ld Y=%ld WIDTH=%ld HEIGHT=%ld",
                   &win, &x, &y, &w, &h) != 5 || win <= 0 || w < 640 || h < 480) {
            fprintf(stderr, "refcap: game window not present/too small for %s\n", name);
            return -1;
        }
        long cx = (w - 640) / 2, cy = (h - 480) / 2; /* game area centered */
        if (run("import -display %s -window %ld -crop 640x480+%ld+%ld %s",
                eq_disp, win, cx, cy, sq(ppm, eq_ppm, sizeof(eq_ppm))) != 0)
            return -1;
    }
    if (dry_run()) return 0;
    if (ppm_validate(ppm) < 0) {
        fprintf(stderr, "refcap: capture %s invalid/truncated\n", name);
        unlink(ppm);
        return -1;
    }
    if (chmod(ppm, 0600) != 0) { /* captures are private owner data */
        unlink(ppm);
        return -1;
    }
    return 0;
}

/* Count processes whose environ EXACTLY carries our WINEPREFIX variable and
 * whose cmdline mentions wine/swat. Prefilter uses fixed-string grep (no
 * regex metacharacter surprises); the exact check is a full-line -Fqx. */
/* Count processes whose environ EXACTLY carries our WINEPREFIX variable and
 * whose cmdline mentions wine/swat. Self-safe: this popen shell (and its
 * children) inherit WINEPREFIX when the caller exported it, so the snippet
 * excludes $$ and children-of-$$, and the regex avoids matching its own
 * literal text via character classes. */
static int game_procs(const char *prefix)
{
    char pat[2048], eq[4096], cmd[16384];
    snprintf(pat, sizeof(pat), "WINEPREFIX=%s", prefix);
    sq(pat, eq, sizeof(eq));
    snprintf(cmd, sizeof(cmd),
             "n=0; for p in $(grep -lF %s /proc/[0-9]*/environ 2>/dev/null | cut -d/ -f3); do "
             "[ \"$p\" = \"$$\" ] && continue; "
             "grep -q \"^PPid:[[:space:]]*$$\" /proc/$p/status 2>/dev/null && continue; "
             "tr '\\0' '\\n' < /proc/$p/environ 2>/dev/null | grep -Fqx %s && "
             "tr '\\0' ' ' < /proc/$p/cmdline 2>/dev/null | grep -qiE 'win[e]|swat\\.ex[e]' && n=$((n+1)); done; echo $n",
             eq, eq);
    if (dry_run()) return 1;
    FILE *pi = popen(cmd, "r");
    if (!pi) return -1;
    int n = -1;
    fscanf(pi, "%d", &n);
    pclose(pi);
    return n;
}

static void launch_game(const char *game, const char *prefix)
{
    char eg[2048], ep[2048], ed[256], el[2048], logp[1024];
    const char *logdir = env_or("SWAT3_REF_LOGDIR", "/srv/storage/tmp");
    snprintf(logp, sizeof(logp), "%s/refcap-boot.log", logdir);
    run("mkdir -p %s", sq(logdir, el, sizeof(el)));
    run("cd %s && WINEPREFIX=%s DISPLAY=%s setsid bash -c "
        "'wine explorer /desktop=swat,640x480 swat.exe > %s 2>&1' "
        "</dev/null >/dev/null 2>&1 &",
        sq(game, eg, sizeof(eg)), sq(prefix, ep, sizeof(ep)),
        sq(env_or("SWAT3_REF_DISPLAY", DISP_DFLT), ed, sizeof(ed)),
        sq(logp, el, sizeof(el)));
}

/* Prefix-scoped stop: exact WINEPREFIX variable match + wine/swat cmdline,
 * then wineserver -k on exactly that prefix. Returns shell status (0 = ok). */
static int cleanup(void)
{
    char pat[2048], eq[4096], ep[2048];
    const char *prefix = env_or("SWAT3_REF_PREFIX", PREFIX_DFLT);
    snprintf(pat, sizeof(pat), "WINEPREFIX=%s", prefix);
    sq(pat, eq, sizeof(eq));
    sq(prefix, ep, sizeof(ep));
    return run("for p in $(grep -lF %s /proc/[0-9]*/environ 2>/dev/null | cut -d/ -f3); do "
        "[ \"$p\" = \"$$\" ] && continue; "
        "grep -q \"^PPid:[[:space:]]*$$\" /proc/$p/status 2>/dev/null && continue; "
        "tr '\\0' '\\n' < /proc/$p/environ 2>/dev/null | grep -Fqx %s && "
        "tr '\\0' ' ' < /proc/$p/cmdline 2>/dev/null | "
        "grep -qE '(^| )([^ ]*/)?(win[e]|wine64|wineserve[r]|swat\\.ex[e])( |$)' && kill $p 2>/dev/null; done; "
        "WINEPREFIX=%s wineserver -k 2>/dev/null; true",
        eq, eq, ep);
}

/* Create/restrict the private output dir (capture modes only). */
static int ensure_out(const char *out)
{
    char eo[2048];
    if (run("mkdir -p %s", sq(out, eo, sizeof(eo))) != 0) {
        fprintf(stderr, "refcap: cannot create output dir %s\n", out);
        return -1;
    }
    if (!dry_run() && chmod(out, 0700) != 0) {
        fprintf(stderr, "refcap: cannot restrict output dir %s\n", out);
        return -1;
    }
    return 0;
}

static int cmd_probe(const char *out, int n)
{
    const char *prefix = env_or("SWAT3_REF_PREFIX", PREFIX_DFLT);
    int fails = 0;
    if (ensure_out(out) != 0) return 1;
    launch_game(env_or("SWAT3_REF_GAME", GAME_DFLT), prefix);
    printf("[refcap] waiting 30 s for boot (wine prefix init + intro)\n");
    if (!dry_run()) sleep(30);
    int procs = game_procs(prefix);
    if (procs <= 0) {
        fprintf(stderr, "refcap: no harness game process alive after boot\n");
        cleanup();
        return 1;
    }
    for (int i = 0; i < n; i++) {
        char name[64];
        snprintf(name, sizeof(name), "probe-%02d", i);
        if (capture(out, name) != 0) {
            fprintf(stderr, "refcap: capture %s missing/invalid\n", name);
            fails++;
        }
        if (!dry_run()) sleep(5);
    }
    if (cleanup() != 0) fails++;
    printf("[refcap] probe done: %d/%d captures ok in %s\n", n - fails, n, out);
    return fails ? 1 : 0;
}

/* Data-driven walk: each line "<name> click x y | key KEY | wait ms | shot".
 * @I@ in names expands to the current mission index (bounds-checked). Names
 * are restricted to [A-Za-z0-9._-] so a walkfile cannot traverse outside the
 * private output dir. Returns failed steps (<0 = walkfile unreadable). */
static int run_walk(const char *out, const char *walkfile, int idx)
{
    char idxs[16];
    snprintf(idxs, sizeof(idxs), "%d", idx);
    FILE *wf = fopen(walkfile, "r");
    if (!wf) { fprintf(stderr, "refcap: cannot open walkfile %s\n", walkfile); return -1; }
    char line[512], edisp[256];
    sq(env_or("SWAT3_REF_DISPLAY", DISP_DFLT), edisp, sizeof(edisp));
    int steps = 0, fails = 0;
    while (fgets(line, sizeof(line), wf)) {
        char name[128], act[32], arg1[128], arg2[128];
        if (line[0] == '#' || line[0] == '\n') continue;
        int n = sscanf(line, "%127s %31s %127s %127s", name, act, arg1, arg2);
        if (n < 2) { fprintf(stderr, "refcap: bad walk line: %s", line); fails++; continue; }
        /* sanitise name: no path components, no traversal ('@' allowed — it
         * is the @I@ placeholder, expanded below; leftovers are rejected) */
        int bad = 0;
        for (const char *p = name; *p; p++)
            if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                  (*p >= '0' && *p <= '9') || *p == '_' || *p == '-' ||
                  *p == '.' || *p == '@')) { bad = 1; break; }
        if (bad || strstr(name, "..")) {
            fprintf(stderr, "refcap: illegal capture name %s\n", name);
            fails++;
            continue;
        }
        /* bounds-checked @I@ expansion; unique per-mission names: lines
         * without @I@ get a "m<idx>-" prefix so missions never overwrite
         * each other's captures */
        char cname[272];
        size_t cap = sizeof(cname);
        size_t o = 0, i = 0, il = strlen(idxs);
        int had_ph = 0;
        if (idx > 0 && !strstr(name, "@I@")) {
            int w = snprintf(cname, cap, "m%s-", idxs);
            if (w < 0 || (size_t)w >= cap) { fprintf(stderr, "refcap: name too long: %s\n", name); fails++; continue; }
            o = (size_t)w;
        }
        while (name[i] && o + 1 < cap) {
            if (name[i] == '@' && !strncmp(name + i, "@I@", 3)) {
                if (o + il >= cap) { o = cap; break; } /* would overflow: fail */
                memcpy(cname + o, idxs, il);
                o += il;
                i += 3;
                had_ph = 1;
            } else {
                cname[o++] = name[i++];
            }
        }
        if (o >= cap) {
            fprintf(stderr, "refcap: bad/overflowing capture name %s\n", name);
            fails++;
            continue;
        }
        (void)had_ph;
        cname[o] = '\0';
        if (strchr(cname, '@')) { /* leftover lone placeholders are invalid */
            fprintf(stderr, "refcap: bad placeholder in capture name %s\n", name);
            fails++;
            continue;
        }
        steps++;
        if (!strcmp(act, "click")) {
            if (n < 4) { fprintf(stderr, "refcap: click needs x y: %s", line); fails++; continue; }
            char ex[256], ey[256];
            sq(arg1, ex, sizeof(ex)); sq(arg2, ey, sizeof(ey));
            if (run("DISPLAY=%s xdotool mousemove %s %s click 1", edisp, ex, ey) != 0)
                fails++;
        } else if (!strcmp(act, "key")) {
            if (n < 3) { fprintf(stderr, "refcap: key needs a keysym: %s", line); fails++; continue; }
            char ek[256];
            sq(arg1, ek, sizeof(ek));
            if (run("DISPLAY=%s xdotool key %s", edisp, ek) != 0)
                fails++;
        } else if (!strcmp(act, "wait")) {
            if (n < 3) { fprintf(stderr, "refcap: wait needs ms: %s", line); fails++; continue; }
            int ms = atoi(arg1);
            if (ms < 0 || ms > 60000) {
                fprintf(stderr, "refcap: wait ms out of range (0..60000): %s", line);
                fails++;
                continue;
            }
            printf("[refcap] wait %d ms\n", ms);
            if (!dry_run()) usleep((useconds_t)ms * 1000);
            continue; /* no capture for pure waits */
        } else if (!strcmp(act, "shot")) {
            /* capture only */
        } else {
            fprintf(stderr, "refcap: unknown action %s\n", act);
            fails++;
            continue;
        }
        if (capture(out, cname) != 0) fails++;
    }
    fclose(wf);
    printf("[refcap] walk %s: %d steps, %d failed\n", walkfile, steps, fails);
    return fails;
}

/* Shell walk. Without walkfile: document the CD-key gate (exit 3). With
 * walkfile: boot and run the data-driven walk (usable the moment the key
 * gate is passed — coordinates live in the walkfile, not in the binary). */
static int cmd_shell(const char *out, const char *walkfile)
{
    const char *prefix = env_or("SWAT3_REF_PREFIX", PREFIX_DFLT);
    if (ensure_out(out) != 0) return 1;
    if (!walkfile) {
        launch_game(env_or("SWAT3_REF_GAME", GAME_DFLT), prefix);
        if (!dry_run()) sleep(30);
        if (game_procs(prefix) <= 0) {
            fprintf(stderr, "refcap: no harness game process alive after boot\n");
            cleanup();
            return 1;
        }
        int gf = 0;
        if (capture(out, "shell-00-cdkey") != 0) gf++;
        if (capture(out, "shell-01-pending-keygate") != 0) gf++;
        if (cleanup() != 0) gf++;
        if (gf) {
            fprintf(stderr, "refcap: gate-state captures/stop failed\n");
            return 1;
        }
        printf("[refcap] shell walk stopped at CD-key gate (exit 3, docs/REFERENCE-HARNESS.md §3); "
               "pass a walkfile to run the screen walk\n");
        return 3;
    }
    launch_game(env_or("SWAT3_REF_GAME", GAME_DFLT), prefix);
    if (!dry_run()) sleep(30);
    if (game_procs(prefix) <= 0) {
        fprintf(stderr, "refcap: no harness game process alive after boot\n");
        cleanup();
        return 1;
    }
    int fails = run_walk(out, walkfile, 0);
    if (cleanup() != 0) fails++;
    return fails ? 1 : 0;
}

static int cmd_missions(const char *out, int first, int last, const char *walkfile)
{
    if (!walkfile) {
        fprintf(stderr, "refcap: missions walk requires a walkfile (docs/REFERENCE-HARNESS.md §3/§5); "
                        "refusing to run blind (exit 3 = gated)\n");
        return 3;
    }
    const char *prefix = env_or("SWAT3_REF_PREFIX", PREFIX_DFLT);
    if (ensure_out(out) != 0) return 1;
    launch_game(env_or("SWAT3_REF_GAME", GAME_DFLT), prefix);
    if (!dry_run()) sleep(30);
    if (game_procs(prefix) <= 0) {
        fprintf(stderr, "refcap: no harness game process alive after boot\n");
        cleanup();
        return 1;
    }
    int fails = 0;
    for (int i = first; i <= last; i++)
        if (run_walk(out, walkfile, i) != 0) fails++; /* counts <0 walkfile errors too */
    if (cleanup() != 0) fails++;
    return fails ? 1 : 0;
}

static int parse_int(const char *s, int *ok)
{
    char *end;
    long v = strtol(s, &end, 10);
    *ok = (*s && !*end && v > 0 && v <= 10000);
    return (int)v;
}

int main(int argc, char **argv)
{
    umask(0077); /* captures are private from creation, not retroactively */
    if (argc < 2) {
        fprintf(stderr, "usage: refcap <probe [n]|shell [walkfile]|"
                        "missions <first> <last> <walkfile>|cleanup>\n");
        return 2;
    }
    const char *out = env_or("SWAT3_REF_OUT", OUT_DFLT);

    if (!strcmp(argv[1], "cleanup")) return cleanup() == 0 ? 0 : 1;
    if (!strcmp(argv[1], "probe")) {
        int ok = 0, n = argc > 2 ? parse_int(argv[2], &ok) : 6;
        if (argc > 2 && !ok) {
            fprintf(stderr, "refcap: bad probe count %s\n", argv[2]);
            return 2;
        }
        return cmd_probe(out, n);
    }
    if (!strcmp(argv[1], "shell"))
        return cmd_shell(out, argc > 2 ? argv[2] : NULL);
    if (!strcmp(argv[1], "missions")) {
        if (argc < 5) return cmd_missions(out, 1, 28, NULL);
        int ok1 = 0, ok2 = 0;
        int first = parse_int(argv[2], &ok1), last = parse_int(argv[3], &ok2);
        if (!ok1 || !ok2 || first > last) {
            fprintf(stderr, "refcap: bad mission range %s..%s\n", argv[2], argv[3]);
            return 2;
        }
        return cmd_missions(out, first, last, argv[4]);
    }
    fprintf(stderr, "refcap: unknown mode %s\n", argv[1]);
    return 2;
}
