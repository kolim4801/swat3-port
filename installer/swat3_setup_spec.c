/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SWAT3_SETUP_VERSION
#define SWAT3_SETUP_VERSION "1.0.3"
#endif
#include "gogsetup/gogsetup_wizard.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const ids[] = { "1207658946", NULL };
static const char *const hints[] = { "SWAT 3", "SWAT 3 Tactical Game of the Year Edition", "SWAT3", NULL };
static const char *const prefixes[] = { "setup_swat3", "setup_swat_3", NULL };
static const char *const secondary_hints[] = { "SWAT 4", "SWAT 4 Gold Edition", "SWAT4", NULL };
static const GogOptionSpec options[] = {
    { "window_mode", "Window Mode", GOG_OPT_CHOICE, "fullscreen", { "Fullscreen", "1280x720", "1024x768", "800x600" }, { "fullscreen", "1280x720", "1024x768", "800x600" }, 4 },
    { "resolution_tier", "Render Tier", GOG_OPT_CHOICE, "hd", { "HD (720p)", "Full HD (1080p)", "Classic" }, { "hd", "fhd", "classic" }, 3 },
    { "detail_level", "Detail", GOG_OPT_CHOICE, "2", { "High", "Medium", "Low" }, { "2", "1", "0" }, 3 },
    { "aim_assist", "Aim Assist", GOG_OPT_CHOICE, "auto", { "Auto", "On", "Off" }, { "auto", "on", "off" }, 3 },
    { "vsync", "Enable VSync", GOG_OPT_BOOL, "true", { NULL }, { NULL }, 0 },
    { "gpu_world", "GPU World Renderer", GOG_OPT_BOOL, "true", { NULL }, { NULL }, 0 },
    { "voip_enabled", "Enable VoIP", GOG_OPT_BOOL, "true", { NULL }, { NULL }, 0 }
};
static bool resolve(const char *cand, char *out, size_t cap, bool secondary)
{
    char dir[GOG_MAX_PATH], found[GOG_MAX_PATH], sub[GOG_MAX_PATH];
    size_t i, j;
    static const char *const roots[] = { "Content", "ContentExpansion" };
    for (i = 0; i < 2; ++i) {
        if (i == 0) { if (!gog_canonical_dir(cand, dir, sizeof dir)) continue; }
        else if (!gog_ci_find(cand, "app", found, sizeof found) || !gog_canonical_dir(found, dir, sizeof dir)) continue;
        if (!secondary) {
            if (gog_ci_find(dir, "Swatdata.res", found, sizeof found) && gog_is_file(found) &&
                gog_ci_find(dir, "Scenes.res", found, sizeof found) && gog_is_file(found)) return gog_canonical_dir(dir, out, cap);
        } else for (j = 0; j < 2; ++j) {
            if (gog_ci_find(dir, roots[j], sub, sizeof sub) && gog_is_dir(sub) &&
                gog_ci_find(sub, "Maps", found, sizeof found) && gog_is_dir(found)) return gog_canonical_dir(dir, out, cap);
        }
    }
    return false;
}
static bool resolve_data(const char *c, char *o, size_t n) { return resolve(c, o, n, false); }
static bool resolve_secondary(const char *c, char *o, size_t n) { return resolve(c, o, n, true); }
static const char *choice(const GogLauncherConfig *cfg, const char *key, const char *fallback, const char *const *values, size_t count)
{
    const char *v = gog_cfg_get(cfg, key); size_t i;
    for (i = 0; v && i < count; ++i) if (!strcmp(v, values[i])) return values[i];
    return fallback;
}
static bool equal(const char *s, size_t len, const char *name)
{
    size_t i; if (strlen(name) != len) return false;
    for (i = 0; i < len; ++i) if (tolower((unsigned char)s[i]) != (unsigned char)name[i]) return false;
    return true;
}
static bool merge_settings(const char *path, const char *const *values, bool secondary)
{
    static const char *const keys[] = { "width", "height", "fullscreen", "detail_level", "voip_enabled", "aim_assist", "swat4_gamedata" };
    static const char *const names[] = { "", "[video]", "[audio]", "[input]", "[paths]" };
    static const size_t start[] = { 0, 0, 4, 5, 6 }, endkey[] = { 0, 4, 5, 6, 7 };
    enum { INPUT_MAX = 65536, OUTPUT_MAX = 131072 };
    char *input = malloc(INPUT_MAX), *output = malloc(OUTPUT_MAX);
    size_t len = 0, used = 0, pos = 0, i; unsigned seen = 0, sections = 0; int section = 0;
    bool missing = false, ok = false;
    if (!input || !output) goto done;
    if (!gog_read_file_bounded(path, input, INPUT_MAX, &len, &missing) && !missing) goto done;
#define APPEND(p, n) do { size_t n_ = (n); if (n_ > OUTPUT_MAX - used) goto done; memcpy(output + used, (p), n_); used += n_; } while (0)
#define ADD_KEY(k) do { if (used && output[used - 1] != '\n') APPEND("\n", 1); APPEND(keys[k], strlen(keys[k])); APPEND("=", 1); APPEND(values[k], strlen(values[k])); APPEND("\n", 1); } while (0)
#define MISSING(s) do { for (i = start[s]; i < endkey[s]; ++i) if (!(seen & (1u << i)) && (i != 6 || secondary)) { ADD_KEY(i); seen |= 1u << i; } } while (0)
    while (pos < len) {
        size_t end = pos, a, b, eq;
        while (end < len && input[end] != '\n') ++end;
        a = pos; b = end; while (a < b && isspace((unsigned char)input[a])) ++a;
        while (b > a && isspace((unsigned char)input[b - 1])) --b;
        if (b > a && input[a] == '[' && input[b - 1] == ']') {
            int s; if (section) MISSING(section); section = 0;
            for (s = 1; s <= 4; ++s) if (equal(input + a, b - a, names[s])) { section = s; sections |= 1u << s; break; }
        } else if (section && a < b && input[a] != ';' && input[a] != '#') {
            eq = a; while (eq < b && input[eq] != '=') ++eq;
            if (eq < b) { size_t k = eq; while (k > a && isspace((unsigned char)input[k - 1])) --k;
                for (i = start[section]; i < endkey[section]; ++i) if (equal(input + a, k - a, keys[i])) break;
                if (i < endkey[section] && (i != 6 || secondary)) { ADD_KEY(i); seen |= 1u << i; pos = end < len ? end + 1 : end; continue; }
            }
        }
        APPEND(input + pos, end - pos + (end < len)); pos = end < len ? end + 1 : end;
    }
    if (section) MISSING(section);
    for (section = 1; section <= 4; ++section) if (!(sections & (1u << section)) && (section != 4 || secondary)) {
        if (used && output[used - 1] != '\n') APPEND("\n", 1);
        APPEND(names[section], strlen(names[section])); APPEND("\n", 1); MISSING(section);
    }
    ok = gog_write_file_atomic(path, output, used);
#undef MISSING
#undef ADD_KEY
#undef APPEND
done: free(input); free(output); return ok;
}
static bool write_config(const char *prefix, const char *data, const char *secondary, const GogLauncherConfig *cfg, char *err, size_t err_cap)
{
    static const char *const modes[] = { "fullscreen", "1280x720", "1024x768", "800x600" }, *const levels[] = { "2", "1", "0" }, *const assists[] = { "auto", "on", "off" };
    const char *mode = choice(cfg, "window_mode", "fullscreen", modes, 4), *values[7]; char path[GOG_MAX_PATH];
    (void)data;
    values[0] = !strcmp(mode, "1280x720") || !strcmp(mode, "fullscreen") ? "1280" : !strcmp(mode, "1024x768") ? "1024" : "800";
    values[1] = !strcmp(mode, "1280x720") || !strcmp(mode, "fullscreen") ? "720" : !strcmp(mode, "1024x768") ? "768" : "600";
    values[2] = !strcmp(mode, "fullscreen") ? "1" : "0";
    values[3] = choice(cfg, "detail_level", "2", levels, 3);
    values[4] = gog_cfg_get_bool(cfg, "voip_enabled", true) ? "1" : "0";
    values[5] = choice(cfg, "aim_assist", "auto", assists, 3); values[6] = secondary ? secondary : "";
    if (!gog_path_join(path, sizeof path, prefix, "settings.ini") || !merge_settings(path, values, secondary && *secondary)) {
        if (err && err_cap) (void)snprintf(err, err_cap, "Could not write settings.ini");
        return false;
    }
    return true;
}
static size_t launch(const char *prefix, const char *engine, const char *data, const char *secondary, const GogLauncherConfig *cfg, char *buf, size_t cap, const char **out, size_t max)
{
    static const char *const tiers[] = { "hd", "fhd", "classic" };
    const char *args[12], *tier; char settings[GOG_MAX_PATH]; size_t n = 0, i, used = 0;
    if (!buf || !out || !engine || !data || !gog_path_join(settings, sizeof settings, prefix, "settings.ini")) return 0;
    args[n++] = engine; args[n++] = "--gamedata"; args[n++] = data; args[n++] = "--settings"; args[n++] = settings;
    if (secondary && *secondary) { args[n++] = "--swat4"; args[n++] = secondary; }
    tier = choice(cfg, "resolution_tier", "hd", tiers, 3);
    if (!strcmp(tier, "hd")) args[n++] = "--hd"; else if (!strcmp(tier, "fhd")) args[n++] = "--fhd";
    args[n++] = gog_cfg_get_bool(cfg, "vsync", true) ? "--vsync" : "--no-vsync";
    args[n++] = gog_cfg_get_bool(cfg, "gpu_world", true) ? "--gpu-world" : "--cpu-world";
    args[n++] = gog_cfg_get_bool(cfg, "voip_enabled", true) ? "--voip" : "--no-voip";
    if (max <= n) return 0;
    for (i = 0; i < n; ++i) { size_t len = strlen(args[i]) + 1; if (len > cap - used) { out[0] = NULL; return 0; } memcpy(buf + used, args[i], len); out[i] = buf + used; used += len; }
    out[n] = NULL; return n;
}
static const GogPortSpec g_swat3_spec = {
    .port_id = "swat3port", .display_name = "SWAT 3 + 4 Native Port", .version = SWAT3_SETUP_VERSION,
    .engine_exe_name = "swat3port", .setup_exe_name = "swat3-setup-gui", .default_win_dir = "SWAT3-Port", .default_unix_dir = "swat3port",
    .website_url = "https://goodoldgames.dev/en/page/swat-3", .repo_url = "https://github.com/kolim4801/swat3-port",
    .disclaimer = "This clean-room port is licensed under GPL-3.0-or-later and includes no copyrighted game assets. It requires your own GOG SWAT 3 Tactical GOTY and optionally SWAT 4: Gold Edition. Not affiliated with Sierra, Irrational, Activision, or GOG.com.",
    .source_label = "SWAT 3 Folder / GOG .exe:", .source_hint = "Contains Swatdata.res and Scenes.res", .gog_ids = ids, .folder_hints = hints, .gog_exe_prefixes = prefixes,
    .has_secondary_source = true, .secondary_optional = true, .secondary_label = "SWAT 4 (optional) / GOG .exe:", .secondary_folder_hints = secondary_hints,
    .options = options, .option_count = sizeof options / sizeof options[0], .resolve_data_dir = resolve_data, .resolve_secondary_dir = resolve_secondary,
    .write_native_config = write_config, .build_launch_argv = launch
};
int main(int argc, char **argv) { return gogsetup_run_main(&g_swat3_spec, argc, argv); }
