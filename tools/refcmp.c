/* refcmp.c — reference-capture comparison tool (PAR-R1).
 *
 * Compares two binary P6 PPM captures (as written by `import`/refcap) pixel by
 * pixel and reports max channel delta, mean delta and the fraction of pixels
 * above a tolerance. Exit 0 = PASS (within tolerance), 1 = FAIL, 2 = usage /
 * I/O error. Deliberately dependency-free (no libpng/stb): the harness
 * standardises on P6 PPM so the comparator stays auditable and portable.
 *
 * Build:  gcc -O2 -Wall -Wextra -o refcmp refcmp.c
 * Usage:  refcmp [-t tolerance] [-f maxfrac] <a.ppm> <b.ppm>
 *   -t tolerance   per-channel delta treated as "equal" (default 16)
 *   -f maxfrac     max fraction of pixels allowed over tolerance (default 0.02)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

typedef struct { int w, h; unsigned char *px; } Ppm;

/* Skip whitespace and '#' comments (to end of line) BETWEEN header fields. */
static void ppm_skip_ws(FILE *f)
{
    int c;
    for (;;) {
        c = fgetc(f);
        if (c == '#') {
            do { c = fgetc(f); } while (c != '\n' && c != EOF);
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            continue;
        } else {
            if (c != EOF) ungetc(c, f);
            return;
        }
    }
}

static int ppm_int(FILE *f, int *out)
{
    ppm_skip_ws(f);
    return fscanf(f, "%d", out) == 1;
}

static Ppm *ppm_load(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "refcmp: cannot open %s\n", path); return NULL; }
    char magic[3] = {0};
    if (fscanf(f, "%2s", magic) != 1 || strcmp(magic, "P6") != 0) {
        fprintf(stderr, "refcmp: %s: not a binary P6 PPM\n", path);
        fclose(f); return NULL;
    }
    int w = 0, h = 0, maxv = 0;
    /* 8-bit samples only (maxval <= 255): 16-bit P6 would need two bytes per
     * sample and is rejected rather than misread. */
    if (!ppm_int(f, &w) || !ppm_int(f, &h) || !ppm_int(f, &maxv) ||
        w <= 0 || h <= 0 || maxv <= 0 || maxv > 255 ||
        (long)w * h > 64L * 1024 * 1024) {
        fprintf(stderr, "refcmp: %s: bad/unsupported PPM header "
                        "(8-bit maxval 1..255 required)\n", path);
        fclose(f); return NULL;
    }
    int ws = fgetc(f); /* exactly ONE whitespace byte after maxval */
    if (ws != ' ' && ws != '\t' && ws != '\r' && ws != '\n') {
        fprintf(stderr, "refcmp: %s: missing whitespace after maxval\n", path);
        fclose(f); return NULL;
    }
    Ppm *p = malloc(sizeof(*p));
    if (!p) { fclose(f); return NULL; }
    p->w = w; p->h = h;
    p->px = malloc((size_t)w * h * 3);
    if (!p->px || fread(p->px, 3, (size_t)w * h, f) != (size_t)w * h) {
        fprintf(stderr, "refcmp: %s: truncated pixel data\n", path);
        free(p->px); free(p); fclose(f); return NULL;
    }
    if (fgetc(f) != EOF) { /* no trailing garbage after the raster */
        fprintf(stderr, "refcmp: %s: trailing data after pixels\n", path);
        free(p->px); free(p); fclose(f); return NULL;
    }
    if (maxv != 255) {
        for (long i = 0; i < (long)w * h * 3; i++) {
            if (p->px[i] > maxv) { /* sample above declared maxval: malformed */
                fprintf(stderr, "refcmp: %s: sample %ld exceeds maxval %d\n",
                        path, i, maxv);
                free(p->px); free(p); fclose(f);
                return NULL;
            }
            p->px[i] = (unsigned char)((p->px[i] * 255 + maxv / 2) / maxv);
        }
    }
    fclose(f);
    return p;
}

int main(int argc, char **argv)
{
    int tol = 16;
    double maxfrac = 0.02;
    const char *a_path = NULL, *b_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-t") && i + 1 < argc) tol = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) maxfrac = atof(argv[++i]);
        else if (!a_path) a_path = argv[i];
        else if (!b_path) b_path = argv[i];
        else { a_path = NULL; break; }
    }
    /* NaN-safe: !(x >= 0 && x < 1) is true for NaN */
    if (!a_path || !b_path || tol < 0 || tol > 255 ||
        !(maxfrac >= 0.0 && maxfrac < 1.0)) {
        fprintf(stderr, "usage: refcmp [-t tol(0..255)] [-f maxfrac([0,1))] <a.ppm> <b.ppm>\n");
        return 2;
    }

    Ppm *a = ppm_load(a_path), *b = ppm_load(b_path);
    if (!a || !b) { free(a); free(b); return 2; }
    if (a->w != b->w || a->h != b->h) {
        fprintf(stderr, "refcmp: FAIL dimension mismatch %dx%d vs %dx%d\n",
                a->w, a->h, b->w, b->h);
        free(a->px); free(a); free(b->px); free(b);
        return 1;
    }

    long n = (long)a->w * a->h, over = 0;
    double sum = 0.0;
    int maxd = 0;
    for (long i = 0; i < n; i++) {
        int d = 0;
        for (int c = 0; c < 3; c++) {
            int dd = a->px[3 * i + c] - b->px[3 * i + c];
            if (dd < 0) dd = -dd;
            if (dd > d) d = dd;
        }
        if (d > maxd) maxd = d;
        sum += d;
        if (d > tol) over++;
    }
    double frac = (double)over / n;
    int pass = frac <= maxfrac;
    printf("%s maxd=%d meand=%.3f over_tol=%ld/%ld (%.4f%%, tol=%d, maxfrac=%.4f)\n",
           pass ? "PASS" : "FAIL", maxd, sum / n, over, n, frac * 100.0, tol, maxfrac);
    free(a->px); free(a); free(b->px); free(b);
    return pass ? 0 : 1;
}
