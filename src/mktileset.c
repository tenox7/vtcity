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
#include <sys/stat.h>

#define TILEW 16
#define TILEH 16
#define NTILE 960
#define NSPRITE 6
#define NUI 3			/* hand-editable UI icons (villa/shop/factory) */
#define NALL (NTILE + NSPRITE + NUI)
#define NHALF (NALL * 2)
#define NSLOT 94

static char *imgdir = "../priorart/micropolis/micropolis-activity/images";

/* Hand-editable toolbar icons: extra tiles (ids UI_ID(0..NUI-1), past the map
 * and sprite tiles) seeded from an existing tile so the palette works before
 * any editing, then optionally overridden by tiles.vtfont -- a DECDLD soft
 * font a human draws with `vtfontmaker tiles.vtfont`.  Only the toolbar uses
 * these ids; the map art is untouched. */
#define UI_ID(n) (NTILE + NSPRITE + (n))
static const struct { char *name, *label; int seed; } ui_tiles[NUI] = {
    { "VILLA",   "residential villa",  249 },
    { "SHOP",    "commercial shop",    436 },
    { "FACTORY", "industrial factory", 625 },
};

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

    for (s = 0; s < NUI; s++)		/* seed UI icons from their source tiles */
        memcpy(tiles[UI_ID(s)], tiles[ui_tiles[s].seed], sizeof tiles[0]);
}

/* ---- vtfontmaker-compatible glyph pages (glyphs/tiles-NN.vtfont) ---------
 *
 * A vtfontmaker font holds at most 94 glyphs (a DECDLD 94-char set), so the
 * whole tile set is paged across several files.  Each file is one DECDLD
 * soft font a human opens and draws in vtfontmaker:
 *   ESC P 1;1;0;16;0;2;16;0 { SP@ <glyphs> ESC \
 * one 16x16 full-cell glyph per tile, glyphs separated by ';', 6-row sixel
 * bands by '/'.  Page P holds tiles [P*PAGE .. P*PAGE+PAGE-1]; glyph N on the
 * page is tile P*PAGE + (N-1).  vtfontmaker preserves the comment prefix and
 * ignores whitespace in the body, so glyphs are laid one per line and the
 * header documents the mapping. */

#define PAGE 94				/* glyphs per DECDLD 94-char set */
#define NPAGE ((NALL + PAGE - 1) / PAGE)

/* Human name for a tile id (from the Micropolis constants in sim.h): a
 * specific name for the notable tiles, a category for the rest.  Used to
 * label every glyph in the page headers and the index. */
static const char *tile_name(int t)
{
    if (t == 0) return "bare land / dirt";
    if (t >= 2 && t <= 4) return "river / channel";
    if (t >= 5 && t <= 20) return "river edge";
    if (t >= 21 && t <= 36) return "trees";
    if (t >= 37 && t <= 43) return "woods (forest)";
    if (t >= 44 && t <= 47) return "rubble";
    if (t >= 48 && t <= 51) return "flood water";
    if (t == 52) return "radioactive";
    if (t >= 56 && t <= 63) return "fire";
    if (t == 64) return "road bridge (horizontal)";
    if (t == 65) return "road bridge (vertical)";
    if (t >= 66 && t <= 76) return "road";
    if (t == 77 || t == 78) return "road over power";
    if (t >= 79 && t <= 206) return "road w/ traffic";
    if (t >= 208 && t <= 220) return "power line";
    if (t == 221 || t == 222) return "rail over power";
    if (t >= 224 && t <= 236) return "rail";
    if (t == 237 || t == 238) return "rail-road crossing";
    if (t == 244) return "residential zone (empty)";
    if (t >= 249 && t <= 260) return "house";
    if (t == 409) return "hospital";
    if (t == 418) return "church";
    if (t >= 240 && t <= 422) return "residential building";
    if (t == 427) return "commercial zone (empty)";
    if (t >= 423 && t <= 611) return "commercial building";
    if (t == 616) return "industrial zone (empty)";
    if (t >= 612 && t <= 692) return "industrial building";
    if (t == 698) return "seaport";
    if (t >= 693 && t <= 708) return "seaport lot";
    if (t == 711) return "airport radar";
    if (t == 716) return "airport";
    if (t >= 709 && t <= 744) return "airport lot";
    if (t == 750) return "coal power plant";
    if (t >= 745 && t <= 760) return "coal plant lot";
    if (t == 765) return "fire station";
    if (t >= 761 && t <= 769) return "fire station lot";
    if (t == 774) return "police station";
    if (t >= 770 && t <= 778) return "police station lot";
    if (t == 784) return "stadium";
    if (t == 800) return "stadium (in use)";
    if (t >= 779 && t <= 810) return "stadium lot";
    if (t == 816) return "nuclear power plant";
    if (t >= 811 && t <= 826) return "nuclear plant lot";
    if (t == 827) return "no-power bolt";
    if (t >= 828 && t <= 831) return "drawbridge, open (horiz)";
    if (t >= 832 && t <= 839) return "airport radar (anim)";
    if (t >= 840 && t <= 843) return "fountain (anim)";
    if (t >= 844 && t <= 851) return "industry flag (anim)";
    if (t >= 852 && t <= 883) return "smoke (anim)";
    if (t >= 884 && t <= 931) return "coal-plant smoke (anim)";
    if (t >= 932 && t <= 947) return "stadium game (anim)";
    if (t >= 948 && t <= 951) return "drawbridge, open (vert)";
    if (t >= 952 && t <= 959) return "nuclear swirl (anim)";
    if (t == 960) return "sprite: train";
    if (t == 961) return "sprite: helicopter";
    if (t == 962) return "sprite: airplane";
    if (t == 963) return "sprite: ship";
    if (t == 964) return "sprite: monster";
    if (t == 965) return "sprite: tornado";
    if (t == UI_ID(0)) return "TOOLBAR: residential villa";
    if (t == UI_ID(1)) return "TOOLBAR: commercial shop";
    if (t == UI_ID(2)) return "TOOLBAR: industrial factory";
    return "(unused / filler)";
}

/* write tiles [base, base+count) as one vtfontmaker page */
static void write_page(const char *path, int page, int base, int count)
{
    FILE *f = fopen(path, "w");
    int u, band, x, i;

    if (!f) die("cannot write ", path);
    fprintf(f,
        "; VT City tile art -- page %d of %d, tiles %d..%d.\n"
        ";\n"
        "; Edit visually:  vtfontmaker %s   (needs a VT525 or compatible)\n"
        "; Space toggles a pixel, F10 opens the menu, then save.  Rebake all\n"
        "; pages into the game with:  make tileset && make\n"
        ";\n"
        "; This page's glyphs (the char is what vtfontmaker shows you):\n",
        page, NPAGE, base, base + count - 1, path);
    for (u = 0; u < count; u++)
        fprintf(f, ";   glyph %2d  char '%c'  = tile %3d  %s\n",
                u + 1, 33 + u, base + u, tile_name(base + u));
    fputs("\033P1;1;0;16;0;2;16;0{ @\n", f);
    for (u = 0; u < count; u++) {
        int t = base + u;
        if (u) fputs(";\n", f);
        for (band = 0; band < 16; band += 6) {
            if (band) fputc('/', f);
            for (x = 0; x < 16; x++) {
                int v = 0;
                for (i = 0; i < 6 && band + i < 16; i++)
                    if (tiles[t][band + i][x]) v |= 1 << i;
                fputc(63 + v, f);
            }
        }
        fputc('\n', f);
    }
    fputs("\033\\\n", f);
    fclose(f);
}

/* overlay hand-edited glyphs from a vtfontmaker page onto tiles [base,base+count).
 * The glyph cell may be any WxH (whatever vtfontmaker saved); it is nearest-
 * resampled to 16x16.  A missing file or glyph leaves the existing art. */
static int read_page(const char *path, int base, int count)
{
    static char buf[1 << 17];
    static unsigned char dec[32][16];
    FILE *f = fopen(path, "rb");
    char *q, *body, *end;
    int n, np = 0, p[8], gw = 16, gh = 16, u, band, col, used, x, y;

    if (!f) return 0;
    n = (int)fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;

    q = strstr(buf, "\033P");
    if (!q) { fprintf(stderr, "mktileset: %s: no DECDLD found\n", path); return 0; }
    memset(p, 0, sizeof p);
    for (q += 2; *q && *q != '{'; q++) {
        if (*q == ';') { if (np < 7) np++; }
        else if (*q >= '0' && *q <= '9') p[np] = p[np] * 10 + (*q - '0');
    }
    if (*q != '{') return 0;
    if (p[3] >= 1 && p[3] <= 16) gw = p[3];		/* Pcmw */
    if (p[6] >= 1 && p[6] <= 32) gh = p[6];		/* Pcmh */
    for (q++; *q == ' ' || (*q >= '!' && *q <= '/'); q++) ;  /* Dscs intermediates */
    if (*q) q++;					/* Dscs final char */
    body = q;
    if ((end = strstr(body, "\033\\")) != NULL) *end = 0;

    u = band = col = used = 0;
    memset(dec, 0, sizeof dec);
    for (q = body; ; q++) {
        int c = (unsigned char)*q;
        if (c == ';' || c == 0) {
            if (used && u < count)
                for (y = 0; y < 16; y++)
                    for (x = 0; x < 16; x++)
                        tiles[base + u][y][x] = dec[y * gh / 16][x * gw / 16];
            u++; band = col = used = 0;
            memset(dec, 0, sizeof dec);
            if (!c) break;
        } else if (c == '/') {
            band++; col = 0;
        } else if (c >= '?' && c <= '~') {
            int v = c - 63, k;
            for (k = 0; k < 6; k++)
                if ((v & (1 << k)) && band * 6 + k < gh && col < gw)
                    dec[band * 6 + k][col] = 1;
            col++; used = 1;
        }
    }
    return 1;
}

/* page geometry: page p covers [p*PAGE, ...), clamped to NALL */
static int page_count(int p)
{
    int c = NALL - p * PAGE;
    return c > PAGE ? PAGE : c;
}

/* a flat "tile -> page/glyph + name" index so the whole set is greppable
 * (e.g.  grep 'coal power' glyphs/INDEX.txt  ->  which file and glyph) */
static void write_index(const char *dir)
{
    char path[512];
    FILE *f;
    int t;

    snprintf(path, sizeof path, "%s/INDEX.txt", dir);
    f = fopen(path, "w");
    if (!f) die("cannot write ", path);
    fputs("VT City tile index -- which page/glyph draws each tile.\n"
          "Open the page in vtfontmaker, edit the listed glyph, then run"
          " `make tileset && make`.\n\n"
          "tile   page  glyph  char   name\n"
          "----   ----  -----  ----   ----\n", f);
    for (t = 0; t < NALL; t++)
        fprintf(f, "%4d   tiles-%02d  %2d   '%c'   %s\n",
                t, t / PAGE, t % PAGE + 1, 33 + t % PAGE, tile_name(t));
    fclose(f);
}

static void write_all_pages(const char *dir)
{
    char path[512];
    int p;

    mkdir(dir, 0755);
    for (p = 0; p < NPAGE; p++) {
        snprintf(path, sizeof path, "%s/tiles-%02d.vtfont", dir, p);
        write_page(path, p, p * PAGE, page_count(p));
    }
    write_index(dir);
    printf("wrote %d editable pages + INDEX.txt to %s/ (tiles 0..%d, %d per page)\n",
           NPAGE, dir, NALL - 1, PAGE);
}

static void read_all_pages(const char *dir)
{
    char path[512];
    int p, got = 0;

    for (p = 0; p < NPAGE; p++) {
        snprintf(path, sizeof path, "%s/tiles-%02d.vtfont", dir, p);
        got += read_page(path, p * PAGE, page_count(p));
    }
    if (got) printf("overlaid %d edited page(s) from %s/\n", got, dir);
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

    if (t >= NTILE + NSPRITE) {
        static const char *ui[NUI] = { "Rr", "Cc", "Ii" };
        p = ui[t - (NTILE + NSPRITE)];
    } else if (t >= NTILE) {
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
               "#define VT_NALLTILE %d\n#define VT_NHALF %d\n",
            NTILE, NSPRITE, NALL, NHALF);
    for (t = 0; t < NUI; t++)		/* hand-editable toolbar icon ids */
        fprintf(f, "#define VT_UI_%s %d\n", ui_tiles[t].name, UI_ID(t));
    fputc('\n', f);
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
    const char *out = NULL, *demo = NULL, *fontin = NULL, *fontout = NULL;
    int i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-i") && i + 1 < argc) imgdir = argv[++i];
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-d") && i + 1 < argc) demo = argv[++i];
        else if (!strcmp(argv[i], "-f") && i + 1 < argc) fontin = argv[++i];
        else if (!strcmp(argv[i], "-editfont") && i + 1 < argc) fontout = argv[++i];
        else die("usage: mktileset [-i imgdir] [-o out.h] [-f glyphsdir]"
                 " [-editfont glyphsdir] [-d demoprefix]", 0);
    }

    load_tiles();				/* also seeds the UI icons */
    if (fontin) read_all_pages(fontin);		/* overlay hand-edited tiles */
    if (fontout) write_all_pages(fontout);	/* (re)seed the editable pages */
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
