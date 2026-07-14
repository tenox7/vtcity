/* mktileset - package the original Micropolis tile art for VT City.
 *
 * Reads the 2-color 16x16 tile strip (tilesbw.xpm) and the sprite XPMs and
 * emits vt_tiles.h: raw 1-bit bitmaps for all 960 tiles (+6 sprite tiles),
 * a half-tile alias table (identical 8x16 halves share one id), and
 * per-tile ASCII preview pairs for headless -shot dumps.
 *
 * The game renders one map tile as two adjacent DRCS characters and streams
 * glyph definitions into the terminal's 94 soft-font slots on demand, so
 * every visible tile shows the original bitmap art (nearest cached art fills
 * in while a glyph is still queued).
 *
 * Host-side dev tool, like genres.  Output header is committed to git.
 *
 *   mktileset [-i imagesdir] [-o vt_tiles.h] [-d demoprefix]
 *     -d  write demoprefix{340,320,420}.vt raw escape demo files
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TILEW 16
#define TILEH 16
#define NTILE 960
#define NSPRITE 6
#define NALL (NTILE + NSPRITE)
#define NHALF (NALL * 2)
#define NSLOT 94

static char *imgdir = "../priorart/micropolis/micropolis-activity/images";

static const char *sprite_files[NSPRITE] = {
    "obj1-0.xpm",               /* train */
    "obj2-0.xpm",               /* helicopter */
    "obj3-0.xpm",               /* airplane */
    "obj4-0.xpm",               /* ship */
    "obj5-3.xpm",               /* monster */
    "obj6-0.xpm",               /* tornado */
};

/* ---- XPM loading ---- */

typedef struct { int w, h; unsigned char *px; } Img;    /* px: 1 = black */

static void die(const char *msg, const char *arg)
{
    fprintf(stderr, "mktileset: %s%s\n", msg, arg ? arg : "");
    exit(1);
}

/* return malloc'd array of quoted strings from an XPM file */
static char **xpm_strings(const char *path, int *count)
{
    FILE *f = fopen(path, "r");
    char line[1024], **v = NULL;
    int n = 0, cap = 0;

    if (!f) die("cannot open ", path);
    while (fgets(line, sizeof line, f)) {
        char *a = strchr(line, '"'), *b;
        if (!a) continue;
        b = strchr(++a, '"');
        if (!b) continue;
        *b = 0;
        if (n == cap) {
            cap = cap ? cap * 2 : 1024;
            v = realloc(v, cap * sizeof *v);
        }
        v[n++] = strdup(a);
    }
    fclose(f);
    *count = n;
    return v;
}

/* luminance of "#RRGGBB" / "#RRRRGGGGBBBB", None = white */
static int color_dark(const char *c)
{
    long r, g, b;
    int d;
    char buf[5];

    if (!c || *c != '#') return 0;              /* None etc -> background */
    d = (int)strlen(c + 1) / 3;
    if (d < 1 || d > 4) return 0;
    memcpy(buf, c + 1, d);       buf[d] = 0; r = strtol(buf, 0, 16);
    memcpy(buf, c + 1 + d, d);   buf[d] = 0; g = strtol(buf, 0, 16);
    memcpy(buf, c + 1 + 2 * d, d); buf[d] = 0; b = strtol(buf, 0, 16);
    r = r * 255 / ((1L << 4 * d) - 1);
    g = g * 255 / ((1L << 4 * d) - 1);
    b = b * 255 / ((1L << 4 * d) - 1);
    return (r * 30 + g * 59 + b * 11) / 100 < 128;
}

static Img xpm_load(const char *path)
{
    int n, w = 0, h = 0, nc = 0, cpp = 0, i, x, y;
    char **v = xpm_strings(path, &n);
    unsigned char dark[256];
    Img im;

    if (n < 1 || sscanf(v[0], "%d %d %d %d", &w, &h, &nc, &cpp) != 4)
        die("bad XPM header: ", path);
    if (cpp != 1) die("XPM cpp != 1: ", path);
    if (n < 1 + nc + h) die("truncated XPM: ", path);
    memset(dark, 0, sizeof dark);
    for (i = 0; i < nc; i++) {
        char *s = v[1 + i], *p;
        unsigned char key = (unsigned char)s[0];
        p = strstr(s + 1, "c ");
        if (!p) p = strstr(s + 1, "c\t");
        dark[key] = p ? color_dark(p + 2) : 0;
    }
    im.w = w; im.h = h;
    im.px = calloc((size_t)w * h, 1);
    for (y = 0; y < h; y++) {
        char *row = v[1 + nc + y];
        for (x = 0; x < w && row[x]; x++)
            im.px[y * w + x] = dark[(unsigned char)row[x]];
    }
    for (i = 0; i < n; i++) free(v[i]);
    free(v);
    return im;
}

/* ---- tile store: NALL tiles of 16x16 ---- */

static unsigned char tiles[NALL][TILEH][TILEW];

static void load_tiles(void)
{
    char path[512];
    Img im;
    int t, x, y, i, j, f, s;

    snprintf(path, sizeof path, "%s/tilesbw.xpm", imgdir);
    im = xpm_load(path);
    if (im.w != TILEW || im.h != NTILE * TILEH) die("unexpected tilesbw.xpm size", 0);
    for (t = 0; t < NTILE; t++)
        for (y = 0; y < TILEH; y++)
            for (x = 0; x < TILEW; x++)
                tiles[t][y][x] = im.px[(t * TILEH + y) * im.w + x];
    free(im.px);

    for (s = 0; s < NSPRITE; s++) {
        snprintf(path, sizeof path, "%s/%s", imgdir, sprite_files[s]);
        im = xpm_load(path);
        if (im.w != im.h || im.w % TILEW) die("bad sprite size: ", sprite_files[s]);
        f = im.w / TILEW;
        for (y = 0; y < TILEH; y++)
            for (x = 0; x < TILEW; x++) {
                int cnt = 0;
                for (j = 0; j < f; j++)
                    for (i = 0; i < f; i++)
                        cnt += im.px[(y * f + j) * im.w + x * f + i];
                tiles[NTILE + s][y][x] = cnt > 0;
            }
        free(im.px);
    }
}

/* ---- halves, aliasing, nearest ranking ---- */

/* half h = (tile, side): 8x16 pixels packed into two 64-bit words */
typedef struct { unsigned long long a, b; } Bits;
static Bits hbits[NHALF];
static short alias[NHALF];              /* lowest id with identical bitmap */

static void build_halves(void)
{
    int h, t, s, y, x, i;

    for (h = 0; h < NHALF; h++) {
        t = h / 2; s = h % 2;
        hbits[h].a = hbits[h].b = 0;
        for (y = 0; y < TILEH; y++)
            for (x = 0; x < 8; x++)
                if (tiles[t][y][s * 8 + x]) {
                    if (y < 8) hbits[h].a |= 1ULL << (y * 8 + x);
                    else       hbits[h].b |= 1ULL << ((y - 8) * 8 + x);
                }
    }
    for (h = 0; h < NHALF; h++) {
        alias[h] = (short)h;
        for (i = 0; i < h; i++)
            if (hbits[i].a == hbits[h].a && hbits[i].b == hbits[h].b &&
                alias[i] == i) {
                alias[h] = (short)i;
                break;
            }
    }
}

/* ---- ASCII preview pairs (headless -shot dumps only) ---- */

static void prev_pair(int t, char out[2])
{
    static const char *road_pv[16] = {
        "==", "||", "--", "||", "//", "\\\\", "\\\\", "//",
        "++", "++", "++", "++", "++", "-|", "|-", "~~"
    };
    const char *p = "[]";

    if (t >= NTILE) {
        static const char *spr[NSPRITE] = { "<>", "%%", ">>", "&&", "MM", "@@" };
        p = spr[t - NTILE];
    }
    else if (t == 0) p = "  ";
    else if (t <= 20) p = "~~";
    else if (t <= 36) p = "tt";
    else if (t <= 43) p = "TT";
    else if (t <= 47) p = "::";
    else if (t <= 51) p = "~~";
    else if (t == 52) p = "xx";
    else if (t >= 56 && t <= 63) p = "**";
    else if (t >= 64 && t <= 206) p = road_pv[(t - 64) & 15];
    else if (t >= 208 && t <= 222) p = "..";
    else if (t >= 224 && t <= 238) p = "##";
    else if (t < 249) p = (t == 244) ? "rr" : "..";
    else if (t < 261) p = "hh";
    else if (t < 405) p = "RR";
    else if (t < 414) p = "HH";
    else if (t < 423) p = "++";
    else if (t < 432) p = (t == 427) ? "cc" : "..";
    else if (t < 612) p = "CC";
    else if (t < 621) p = (t == 616) ? "ii" : "..";
    else if (t < 693) p = "II";
    else if (t <= 708) p = (t == 698) ? "SP" : "[]";
    else if (t <= 744) p = (t == 716) ? "AP" : "[]";
    else if (t <= 760) p = (t == 750) ? "PP" : "[]";
    else if (t <= 768) p = (t == 765) ? "FD" : "[]";
    else if (t <= 778) p = (t == 774) ? "PD" : "[]";
    else if (t <= 810) p = (t == 784 || t == 800) ? "SD" : "[]";
    else if (t <= 826) p = (t == 816) ? "NP" : "[]";
    else if (t == 827) p = "!!";
    else if (t <= 831) p = "==";
    else if (t >= 948 && t <= 951) p = "||";
    else if (t >= 932 && t <= 947) p = "SD";
    else p = "**";
    out[0] = p[0];
    out[1] = p[1];
}

/* ---- DRCS glyph emission (demo files) ----------------------------------- */

/* geometry transform: one 8x16 half -> w x h glyph pixels, matching
 * vt_term.c: period-2 dither rows/columns continue their pattern at the
 * target size, structured art resamples centered-nearest. */
static void half_glyph(int h, int w, int gh, unsigned char out[32][16])
{
    unsigned char hb[16][16];
    int t = h / 2, sd = (h % 2) * 8, x, y, per;

    for (y = 0; y < TILEH; y++) {
        per = tiles[t][y][sd] != tiles[t][y][sd + 1];
        for (x = 0; x < 6 && per; x++)
            if (tiles[t][y][sd + x] != tiles[t][y][sd + x + 2]) per = 0;
        for (x = 0; x < w; x++)
            hb[y][x] = per ? (unsigned char)(tiles[t][y][sd] ^ (x & 1))
                           : tiles[t][y][sd + (2 * x + 1) * 8 / (2 * w)];
    }
    for (x = 0; x < w; x++) {
        per = hb[0][x] != hb[1][x];
        for (y = 0; y < 14 && per; y++)
            if (hb[y][x] != hb[y + 2][x]) per = 0;
        for (y = 0; y < gh; y++)
            out[y][x] = per ? (unsigned char)(hb[0][x] ^ (y & 1))
                            : hb[(2 * y + 1) * TILEH / (2 * gh)][x];
    }
}

static void emit_glyph(FILE *f, unsigned char g[32][16], int w, int h)
{
    int band, x, i;
    for (band = 0; band < h; band += 6) {
        if (band) fputc('/', f);
        for (x = 0; x < w; x++) {
            int v = 0;
            for (i = 0; i < 6 && band + i < h; i++)
                if (g[band + i][x]) v |= 1 << i;
            fputc(63 + v, f);
        }
    }
}

/* demo: download a showcase set of halves into the 94 slots and print a
 * labeled mosaic, so the font can be checked on real hardware without
 * running the game */
static void write_demo(const char *prefix, const char *tag, int w, int gh)
{
    static const struct { const char *label; int t0, n; } rows[] = {
        { "water/trees", 2, 0 }, { "roads", 64, 13 }, { "rail", 224, 13 },
        { "wire", 208, 11 }, { "houses", 249, 9 }, { "res zone", 261, 9 },
        { "com zone", 432, 9 }, { "ind zone", 621, 9 }, { "coal plant", 745, 8 },
        { "landmarks", 0, 0 }, { "sprites", NTILE, NSPRITE }
    };
    static const int water_row[] = { 2, 4, 21, 36, 37, 40, 44, 48, 52, 56, 827, -1 };
    static const int marks_row[] = { 698, 716, 750, 765, 774, 784, 816, 409, 418, -1 };
    char path[512];
    FILE *f;
    short slot_of[NHALF];
    int nslot = 0, r, i, c;

    snprintf(path, sizeof path, "%s%s.vt", prefix, tag);
    f = fopen(path, "w");
    if (!f) die("cannot write ", path);
    for (i = 0; i < NHALF; i++) slot_of[i] = -1;

    fputs("\033[2J\033[H", f);
    /* one DECDLD per glyph, loaded lazily as the mosaic references tiles */
    fputs("\033) @", f);
    fprintf(f, "VT City tile demo (%dx%d glyphs)\r\n\r\n", w, gh);
    for (r = 0; r < (int)(sizeof rows / sizeof rows[0]); r++) {
        const int *list = NULL;
        int n = rows[r].n, t;
        if (!strcmp(rows[r].label, "water/trees")) { list = water_row; }
        if (!strcmp(rows[r].label, "landmarks"))   { list = marks_row; }
        fprintf(f, "%-12s ", rows[r].label);
        for (i = 0; list ? list[i] >= 0 : i < n; i++) {
            int s, full = 0, ch2[2];
            t = list ? list[i] : rows[r].t0 + i;
            for (s = 0; s < 2; s++) {
                int h = alias[t * 2 + s];
                if (slot_of[h] < 0) {
                    unsigned char g[32][16];
                    if (nslot >= NSLOT) { full = 1; continue; }
                    slot_of[h] = (short)nslot++;
                    half_glyph(h, w, gh, g);
                    fprintf(f, "\033P0;%d;1;%d;0;2;%d;0{ @", slot_of[h] + 1, w, gh);
                    emit_glyph(f, g, w, gh);
                    fputs("\033\\", f);
                }
                ch2[s] = 33 + slot_of[h];
            }
            /* the 94 slots hold less than the full showcase: be honest
             * about tiles that did not fit instead of showing wrong art */
            if (full) fputs("??", f);
            else fprintf(f, "\033[7m\016%c%c\017\033[m", ch2[0], ch2[1]);
        }
        fputs("\r\n", f);
    }
    fprintf(f, "\r\nall %d slots filled; tiles beyond capacity shown as ??\r\n",
            nslot);
    fclose(f);
    printf("wrote %s\n", path);
    (void)c;
}

/* ---- header emission ------------------------------------------------------ */

static void write_header(const char *out)
{
    FILE *f = fopen(out, "w");
    int t, y, h, n;
    char pv[2];

    if (!f) die("cannot write ", out);
    fputs("/* generated by mktileset - do not edit */\n\n", f);
    fprintf(f, "#define VT_NTILE %d\n#define VT_NSPRITETILE %d\n"
               "#define VT_NALLTILE %d\n#define VT_NHALF %d\n\n",
            NTILE, NSPRITE, NALL, NHALF);
    fputs("extern const unsigned char VtTileBits[VT_NALLTILE][16][2];\n"
          "extern const short VtHalfAlias[VT_NHALF];\n"
          "extern const char VtTilePrev[VT_NALLTILE][2];\n\n"
          "#ifdef VT_TILE_DATA\n", f);

    fputs("const unsigned char VtTileBits[VT_NALLTILE][16][2] = {\n", f);
    for (t = 0; t < NALL; t++) {
        fputs("{", f);
        for (y = 0; y < TILEH; y++) {
            int b0 = 0, b1 = 0, x;
            for (x = 0; x < 8; x++) {
                if (tiles[t][y][x])     b0 |= 1 << x;
                if (tiles[t][y][8 + x]) b1 |= 1 << x;
            }
            fprintf(f, "{%d,%d},", b0, b1);
        }
        fprintf(f, "}%s\n", t < NALL - 1 ? "," : "");
    }
    fputs("};\n", f);

    fputs("const short VtHalfAlias[VT_NHALF] = {", f);
    for (h = 0; h < NHALF; h++)
        fprintf(f, "%s%d", h ? "," : "", alias[h]);
    fputs("};\n", f);

    fputs("const char VtTilePrev[VT_NALLTILE][2] = {", f);
    for (t = 0; t < NALL; t++) {
        prev_pair(t, pv);
        fprintf(f, "%s{%d,%d}", t ? "," : "", pv[0], pv[1]);
    }
    fputs("};\n#endif /* VT_TILE_DATA */\n", f);
    fclose(f);

    n = 0;
    for (h = 0; h < NHALF; h++) if (alias[h] == h) n++;
    printf("wrote %s (%d tiles, %d unique halves)\n", out, NALL, n);
}

int main(int argc, char **argv)
{
    const char *out = NULL, *demo = NULL;
    int i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-i") && i + 1 < argc) imgdir = argv[++i];
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) demo = argv[++i];
        else die("usage: mktileset [-i imgdir] [-o out.h] [-d demoprefix]", 0);
    }

    load_tiles();
    build_halves();

    if (demo) {
        write_demo(demo, "420", 10, 16);	/* full-cell defaults */
        write_demo(demo, "340", 10, 20);
        write_demo(demo, "320", 15, 12);
        write_demo(demo, "420w9", 9, 16);	/* for emulators with 9- or */
        write_demo(demo, "420w8", 8, 16);	/* 8-pixel cells (-w 9 / -w 8) */
    }
    if (out) write_header(out);
    return 0;
}
