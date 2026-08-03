/* tileeditor - VT City tile art editor.
 *
 * Browse and edit the game's 16x16 tile bitmaps, held here as paged DECDLD
 * soft-font files (glyphs/tiles-PP.vtfont, 94 tiles per page; see FORMAT.txt).
 * Each glyph is one tile: glyph N on page PP is tile PP*94 + (N-1).  The tool
 * derives the tile id from the filename and reads tile names from the page's
 * comment header, so the browser and editor show the real tile number + name.
 *
 * A live preview renders each tile exactly the way vtcity draws it (the same
 * period-2 resample as vt_term.c), at 1x (whole tile in one cell) and a 2x
 * zoom (four 8x8 quadrant cells).  Edit, save with 's', then rebake the game:
 * `cd .. && make tileset && make`.
 *
 * Plain C, POSIX termios, no dependencies.  The edit grid is plain ANSI and
 * works on any terminal; the live preview needs a DRCS-capable terminal
 * (VT320/330/340/420/510/520/525, RLogin, MLterm).
 *
 *   cc -O2 -o tileeditor tileeditor.c
 *   ./tileeditor                       edit tiles-00.vtfont (default), [ ] page
 *   ./tileeditor tiles-07.vtfont       start on a specific page
 *   ./tileeditor -c tiles-07.vtfont    parse + re-emit to stdout (no terminal)
 *
 * Options: -w N preview cell width (default 10), -y N height (default 16),
 *          -t 320|340|420 geometry preset.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <signal.h>
#include <errno.h>
#include <sys/select.h>
#include <sys/ioctl.h>

#define MAXG   96          /* glyphs in one page (a 94-char DECDLD set) */
#define PAGE   94          /* tiles per page (must match mktileset.c) */
#define GW     16          /* logical glyph cell (source of truth) */
#define GH     16
#define MAXBUF 65536

/* ---- glyph store ---------------------------------------------------------- */

static unsigned char gly[MAXG][GH][GW];   /* [glyph][y][x], 1 = ink */
static char label[MAXG][48];              /* tile name per glyph (from header) */
static int  ng;

static char prefix[MAXBUF];               /* bytes before ESC P (comments) */
static char params[64] = "1;1;0;16;0;2;16;0";
static char dscs[16]   = " @";            /* Dscs: intermediates + final */
static char path[1024];                   /* current page file (rewritten on [ ]) */
static int  page = -1;                    /* page number from filename, -1 unknown */
static int  base = 0;                      /* first tile id on this page (page*PAGE) */

/* preview target cell (how vtcity resamples the tile) */
static int PW = 10, PH = 16;

/* terminal size (queried at startup; the help line sits on the bottom row) */
static int SCRH = 24, SCRW = 80;

/* ---- file parse / save ---------------------------------------------------- */

/* page number and base tile id from a "tiles-PP.vtfont" filename */
static void set_page(const char *fn)
{
    const char *b = strrchr(fn, '/');
    const char *t = strstr(b ? b + 1 : fn, "tiles-");
    page = -1;
    base = 0;
    if (t && t[6] >= '0' && t[6] <= '9') {
        int v = 0;
        for (t += 6; *t >= '0' && *t <= '9'; t++) v = v * 10 + (*t - '0');
        page = v;
        base = v * PAGE;
    }
}

/* Read tile names from the page's comment header, whose per-glyph lines read
 * "glyph  N  char 'X'  = tile T  NAME".  Keyed by glyph number N. */
static void parse_labels(void)
{
    const char *p = prefix;
    memset(label, 0, sizeof label);
    while ((p = strstr(p, "glyph")) != NULL) {
        const char *q = p + 5, *nl, *t;
        int n = 0;
        while (*q == ' ') q++;
        if (*q < '1' || *q > '9') { p = q; continue; }
        while (*q >= '0' && *q <= '9') n = n * 10 + (*q++ - '0');
        nl = strchr(q, '\n');
        t = strstr(q, "= tile ");
        if (t && (!nl || t < nl) && n >= 1 && n <= MAXG) {
            int i = 0;
            t += 7;                                       /* past "= tile " */
            while (*t == ' ') t++;                        /* right-align pad */
            while (*t >= '0' && *t <= '9') t++;           /* the tile id */
            while (*t == ' ') t++;                        /* gap before name */
            while (*t && *t != '\n' && i < (int)sizeof label[0] - 1)
                label[n - 1][i++] = *t++;
            while (i > 0 && label[n - 1][i - 1] == ' ') i--;
            label[n - 1][i] = 0;
        }
        p = nl ? nl : q;
    }
}

static int load(const char *fn)
{
    static char buf[MAXBUF];
    FILE *f = fopen(fn, "rb");
    char *q, *body, *end, *pp;
    int i, n, band, col;

    if (!f) return 0;
    n = (int)fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;

    q = strstr(buf, "\033P");
    if (!q) { fprintf(stderr, "%s: no DECDLD (ESC P ...) found\n", fn); return 0; }

    set_page(fn);
    memcpy(prefix, buf, q - buf);
    prefix[q - buf] = 0;
    parse_labels();

    q += 2;                                   /* after ESC P */
    for (pp = params, i = 0; *q && *q != '{' && i < (int)sizeof params - 1; q++)
        if ((*q >= '0' && *q <= '9') || *q == ';') params[i++] = *pp++ = *q;
    params[i] = 0;
    if (*q != '{') return 0;
    q++;
    for (i = 0; (*q == ' ' || (*q >= '!' && *q <= '/')) && i < 14; q++)
        dscs[i++] = *q;                       /* Dscs intermediates */
    if (*q) dscs[i++] = *q++;                  /* Dscs final char */
    dscs[i] = 0;

    body = q;
    if ((end = strstr(body, "\033\\")) != NULL) *end = 0;
    else if ((end = strchr(body, '\234')) != NULL) *end = 0;   /* 8-bit ST */

    ng = band = col = 0;
    memset(gly[0], 0, sizeof gly[0]);
    for (q = body;; q++) {
        int c = (unsigned char)*q;
        if (c == ';' || c == 0) {
            if (++ng >= MAXG) break;
            band = col = 0;
            memset(gly[ng], 0, sizeof gly[ng]);
            if (!c) break;
        } else if (c == '/') {
            band++;
            col = 0;
        } else if (c >= '?' && c <= '~') {
            int v = c - 63, k;
            for (k = 0; k < 6; k++)
                if ((v & (1 << k)) && band * 6 + k < GH && col < GW)
                    gly[ng][band * 6 + k][col] = 1;
            col++;
        }
    }
    return 1;
}

/* emit one glyph's sixel body to FILE or fixed buffer via a callback-free path */
static void sixels(char *out, int *len, int g, int w, int h)
{
    int band, x, i, o = 0;
    for (band = 0; band < h; band += 6) {
        if (band) out[o++] = '/';
        for (x = 0; x < w; x++) {
            int v = 0;
            for (i = 0; i < 6 && band + i < h; i++)
                if (gly[g][band + i][x]) v |= 1 << i;
            out[o++] = 63 + v;
        }
    }
    *len = o;
}

/* write the parsed font back out in vtfontmaker/mktileset layout: comment
 * prefix verbatim, then the DECDLD with one glyph per line and the ';'
 * separator on its own line. */
static void emit(FILE *f)
{
    char s[512];
    int i, n;
    fputs(prefix, f);
    fprintf(f, "\033P%s{%s\n", params, dscs);
    for (i = 0; i < ng; i++) {
        if (i) fputs(";\n", f);
        sixels(s, &n, i, GW, GH);
        fwrite(s, 1, n, f);
        fputc('\n', f);
    }
    fputs("\033\\\n", f);
}

static int save(const char *fn)
{
    FILE *f = fopen(fn, "wb");
    if (!f) return 0;
    emit(f);
    fclose(f);
    return 1;
}

/* ---- game-faithful resample (mirrors vt_term.c half_glyph) ----------------
 * Resample an sw x sh source region of glyph g into a PW x PH DRCS cell,
 * preserving period-2 dither exactly the way vtcity does.  The 1x preview
 * uses the two 8x16 halves (region at side*8,0,8,16 == the game's half_glyph);
 * the 2x zoom uses the four 8x8 quadrants (region at qx*8,qy*8,8,8). */
static void region_glyph(int g, int x0, int y0, int sw, int sh, unsigned char out[32][16])
{
    unsigned char s[16][16], hb[16][16];
    int x, y, per;

    for (y = 0; y < sh; y++)
        for (x = 0; x < sw; x++)
            s[y][x] = gly[g][y0 + y][x0 + x];

    for (y = 0; y < sh; y++) {                 /* sw -> PW, keep period-2 dither */
        per = sw >= 2 && s[y][0] != s[y][1];
        for (x = 0; x + 2 < sw && per; x++)
            if (s[y][x] != s[y][x + 2]) per = 0;
        for (x = 0; x < PW; x++)
            hb[y][x] = per ? (unsigned char)(s[y][0] ^ (x & 1))
                           : s[y][(2 * x + 1) * sw / (2 * PW)];
    }
    for (x = 0; x < PW; x++) {                  /* sh -> PH */
        per = sh >= 2 && hb[0][x] != hb[1][x];
        for (y = 0; y + 2 < sh && per; y++)
            if (hb[y][x] != hb[y + 2][x]) per = 0;
        for (y = 0; y < PH; y++)
            out[y][x] = per ? (unsigned char)(hb[0][x] ^ (y & 1))
                            : hb[(2 * y + 1) * sh / (2 * PH)][x];
    }
}

/* ---- terminal output (binary-safe buffer) --------------------------------- */

static char ob[1 << 16];
static int  obn;

static void obs(const char *s) { while (*s) ob[obn++] = *s++; }
static void obc(int c)         { ob[obn++] = (char)c; }

static void obflush(void)
{
    int off = 0, n;
    while (off < obn) {
        n = (int)write(1, ob + off, (size_t)(obn - off));
        if (n < 0) {
            if (errno == EINTR || errno == EAGAIN) continue;
            break;
        }
        off += n;
    }
    obn = 0;
}
static void cup(int r, int c)  { char s[16]; sprintf(s, "\033[%d;%dH", r, c); obs(s); }

static void get_size(void)
{
    struct winsize ws;
    if (ioctl(1, TIOCGWINSZ, &ws) == 0 && ws.ws_row >= 10 && ws.ws_col >= 40) {
        SCRH = ws.ws_row;
        SCRW = ws.ws_col;
    }
}

/* dim help text on the bottom screen row, truncated to the terminal width */
static void help_line(const char *s)
{
    int max = SCRW - 3;
    cup(SCRH, 2);
    obs("\033[0m\033[K\033[2m");
    while (*s && max-- > 0) obc(*s++);
    obs("\033[0m");
}

/* DECDLD a resampled bitmap into a slot; Pe=1 erases only the reloaded char. */
static void drcs_emit(int slot, unsigned char m[32][16])
{
    char hdr[48];
    int band, x, i;

    sprintf(hdr, "\033P0;%d;1;%d;0;2;%d;0{ @", slot + 1, PW, PH);
    obs(hdr);
    for (band = 0; band < PH; band += 6) {
        if (band) obc('/');
        for (x = 0; x < PW; x++) {
            int v = 0;
            for (i = 0; i < 6 && band + i < PH; i++)
                if (m[band + i][x]) v |= 1 << i;
            obc(63 + v);
        }
    }
    obs("\033\\");
}

/* whole 16x16 tile resampled into one cell: the "1 glyph" thumbnail / 1x view.
 * One slot per glyph lets a full 94-glyph page fit the 94 DRCS slots. */
static void drcs_full(int slot, int g)
{
    unsigned char m[32][16];
    region_glyph(g, 0, 0, 16, 16, m);
    drcs_emit(slot, m);
}

/* one 8x8 quadrant (qx,qy in {0,1}): magnified cell for the 2x zoom */
static void drcs_quad(int slot, int g, int qx, int qy)
{
    unsigned char m[32][16];
    region_glyph(g, qx * 8, qy * 8, 8, 8, m);
    drcs_emit(slot, m);
}

/* print DRCS chars from consecutive slots at (row,col), reverse video like the
 * game (SO shifts G1 into GL, SI restores G0) */
static void drcs_print(int row, int col, int first_slot, int n)
{
    int i;
    cup(row, col);
    obs("\033[7m\016");                         /* reverse + shift-out to G1 */
    for (i = 0; i < n; i++) obc(0x21 + first_slot + i);
    obs("\017\033[0m");                         /* shift-in + reset */
}

/* bold box around the cell at (row,col), drawn in its 8 neighbor cells with
 * DEC Special Graphics briefly designated as G0; on=0 erases it */
static void sel_border(int row, int col, int on)
{
    if (on) obs("\033(0\033[1m");
    cup(row - 1, col - 1); obs(on ? "lqk" : "   ");
    cup(row,     col - 1); obc(on ? 'x' : ' ');
    cup(row,     col + 1); obc(on ? 'x' : ' ');
    cup(row + 1, col - 1); obs(on ? "mqj" : "   ");
    if (on) obs("\033[0m\033(B");
}

/* ---- input ---------------------------------------------------------------- */

enum { K_UP = 256, K_DOWN, K_LEFT, K_RIGHT, K_ESC, K_ENTER };

static int waitin(int ms)
{
    fd_set r;
    struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
    FD_ZERO(&r);
    FD_SET(0, &r);
    return select(1, &r, NULL, NULL, &tv) > 0;
}

/* one input byte; XON/XOFF the terminal may inject for flow control is
 * skipped so it never lands mid escape sequence */
static int rdbyte(void)
{
    unsigned char c;
    do {
        if (read(0, &c, 1) != 1) return -1;
    } while (c == 0x11 || c == 0x13);
    return c;
}

static int getkey(void)
{
    int c = rdbyte();
    if (c < 0) return -1;
    if (c == '\033') {
        if (!waitin(40)) return K_ESC;
        c = rdbyte();
        if (c != '[' && c != 'O') return K_ESC;
        c = 0x9b;
    }
    if (c == 0x9b) {                    /* CSI: 8-bit, ESC [ or ESC O */
        switch (rdbyte()) {
            case 'A': return K_UP;
            case 'B': return K_DOWN;
            case 'C': return K_RIGHT;
            case 'D': return K_LEFT;
        }
        return K_ESC;
    }
    if (c == '\r' || c == '\n') return K_ENTER;
    return c;
}

/* ---- screen --------------------------------------------------------------- */

static struct termios saved_term;

static void trestore(void)
{
    tcsetattr(0, TCSAFLUSH, &saved_term);
    obs("\017\033[0m\033[2J\033[H");              /* SI (GL=G0), reset attrs, clear */
    obs("\033P0;0;2{ @\033\\");                   /* erase the soft font */
    obs("\033)B");                                /* G1 back to ASCII */
    obs("\033[?25h");                             /* show cursor */
    obflush();
}

static void onsig(int s) { (void)s; trestore(); _exit(1); }

static void traw(void)
{
    struct termios t;
    tcgetattr(0, &saved_term);
    t = saved_term;
    t.c_lflag &= ~(ICANON | ISIG | ECHO | IEXTEN);
    /* IXON stays ON: the terminal's XOFF must pause our DECDLD bursts or a
     * real terminal's input silo overruns (see vt_term.c).  Our output never
     * contains 0x11/0x13. */
    t.c_iflag &= ~ICRNL;
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    tcsetattr(0, TCSAFLUSH, &t);
    signal(SIGINT, onsig);
    signal(SIGTERM, onsig);
    atexit(trestore);
    get_size();
    /* Establish the DRCS set BEFORE streaming glyphs (as vtcity's vt_open does):
     * the erase-all DECDLD creates the soft set so the later Pe=1 per-glyph
     * loads take.  Without it, some terminals (e.g. WRQ Reflection) leave the
     * slots undefined and fall back to showing the ASCII char at each cell. */
    obs("\033 F");                                /* S7C1T: 7-bit C1 from keyboard */
    obs("\033P0;0;2{ @\033\\");                   /* erase/establish soft set " @" */
    obs("\033) @");                               /* designate soft font as G1 */
    obs("\017");                                  /* SI: GL = G0 (ASCII) */
    obs("\033[?25l");                             /* hide cursor */
}

/* "tile <id>  <name>" for glyph g on the current page */
static const char *lbl(int g)
{
    static char buf[80];
    int tid = (page >= 0 ? base : 0) + g;
    if (label[g][0]) snprintf(buf, sizeof buf, "tile %d  %s", tid, label[g]);
    else             snprintf(buf, sizeof buf, "tile %d", tid);
    return buf;
}

/* ---- browser -------------------------------------------------------------- */

#define BCOLS 16               /* tiles per row */
#define BCELLW 4               /* screen columns per tile (marker + cell + gap) */
#define NZOOM  4               /* slots the 2x zoom borrows (its 4 quadrants) */
#define ZBASE  (94 - NZOOM)    /* first zoom slot; thumbnails use 0..ZBASE-1 */

static int zoom_on = 1;        /* zoom panel below the grid (toggle with 'z') */

/* thumbnails a page can show: all 94 slots, minus the 4 the zoom borrows */
static int thumb_max(void) { return zoom_on ? ZBASE : 94; }

static void load_thumbs(void)
{
    int i, max = thumb_max(), nsl = ng < max ? ng : max;
    for (i = 0; i < nsl; i++) drcs_full(i, i);   /* one DRCS cell per glyph */
}

/* load the tiles-PP.vtfont sibling for page `page+dir`; 1 on success */
static int switch_page(int dir)
{
    char np[1024];
    const char *slash = strrchr(path, '/');
    int p = page + dir, dlen = slash ? (int)(slash - path + 1) : 0;
    if (page < 0 || p < 0) return 0;
    snprintf(np, sizeof np, "%.*stiles-%02d.vtfont", dlen, path, p);
    if (!load(np)) return 0;
    snprintf(path, sizeof path, "%s", np);
    load_thumbs();
    return 1;
}

static int browse(void)          /* returns glyph index to edit, or -1 to quit */
{
    int sel = 0, last = -1, full = 1, k, rows, sr;
    load_thumbs();

    for (;;) {
        rows = (ng + BCOLS - 1) / BCOLS;
        sr = 3 + rows * 2;
        if (full) {                              /* content changed: whole screen */
            int i, tc = ng < thumb_max() ? ng : thumb_max();
            obs("\033[2J\033[H\033[0m");
            cup(1, 3); obs("\033[1mVT City Tile Editor\033[0m  ");
            { char h[64]; sprintf(h, "page %d, tiles %d-%d", page, base, base + ng - 1); obs(h); }
            for (i = 0; i < ng; i++) {
                int r = 3 + (i / BCOLS) * 2, c = 3 + (i % BCOLS) * BCELLW;
                if (i < tc) drcs_print(r, c + 1, i, 1);    /* the tile itself */
                else { cup(r, c + 1); obs("\033[2m.\033[0m"); }  /* zoom borrowed its slot */
            }
            if (zoom_on) { cup(sr + 2, 3); obs("\033[0m2x zoom:"); }
            help_line("arrows move   Enter edit   [ ] page   z zoom   q quit");
            full = 0;
            last = -1;
        }
        /* selection moved: touch only the border, label and zoom.  Skipped
         * while type-ahead is pending so held-down arrows coalesce instead of
         * queueing a slow redraw per repeat. */
        if (sel != last && !waitin(0)) {
            if (last >= 0)
                sel_border(3 + (last / BCOLS) * 2, 4 + (last % BCOLS) * BCELLW, 0);
            sel_border(3 + (sel / BCOLS) * 2, 4 + (sel % BCOLS) * BCELLW, 1);
            cup(sr, 3);
            obs("\033[0m\033[K\033[1m"); obs(lbl(sel)); obs("\033[0m");
            if (zoom_on) {                       /* 2x zoom of the selected tile */
                drcs_quad(ZBASE + 0, sel, 0, 0);
                drcs_quad(ZBASE + 1, sel, 1, 0);
                drcs_quad(ZBASE + 2, sel, 0, 1);
                drcs_quad(ZBASE + 3, sel, 1, 1);
                drcs_print(sr + 3, 3, ZBASE + 0, 2); /* TL TR */
                drcs_print(sr + 4, 3, ZBASE + 2, 2); /* BL BR */
            }
            last = sel;
        }
        obflush();

        k = getkey();
        if (k < 0) return -1;                    /* EOF / closed input */
        switch (k) {
            case K_LEFT:  case 'h': sel = (sel + ng - 1) % ng; break;
            case K_RIGHT: case 'l': sel = (sel + 1) % ng; break;
            case K_UP:    case 'k': sel = (sel - BCOLS + ng) % ng; break;
            case K_DOWN:  case 'j': sel = (sel + BCOLS) % ng; break;
            case '[': if (switch_page(-1)) { sel = 0; full = 1; } break;
            case ']': if (switch_page(+1)) { sel = 0; full = 1; } break;
            case 'z': zoom_on = !zoom_on; load_thumbs(); full = 1; break;
            case K_ENTER: case ' ': return sel;
            case 'q': case K_ESC: return -1;
            default:
                break;
        }
        if (sel >= ng) sel = ng - 1;             /* pages can differ in length */
    }
}

/* ---- editor --------------------------------------------------------------- */

#define EDX 4                 /* grid left column (1-based) */
#define EDY 4                 /* grid top row */

static void ed_preview(int g, const char *status)
{
    const int pc = EDX + GW * 2 + 6;

    drcs_full(0, g);              /* 1x: whole tile in one cell  -> slot 0 */
    drcs_quad(1, g, 0, 0);        /* 2x: TL TR / BL BR quadrants -> slots 1..4 */
    drcs_quad(2, g, 1, 0);
    drcs_quad(3, g, 0, 1);
    drcs_quad(4, g, 1, 1);

    cup(EDY, pc);        obs("\033[0m1x: ");
    drcs_print(EDY, pc + 4, 0, 1);                /* [tile] */

    cup(EDY + 2, pc);    obs("\033[0m2x zoom:");
    drcs_print(EDY + 3, pc, 1, 2);                /* [TL][TR] */
    drcs_print(EDY + 4, pc, 3, 2);                /* [BL][BR] */

    cup(EDY + 6, pc);    obs("\033[2mgrid: block=on dot=off\033[0m");
    cup(EDY + 7, pc);    obs("\033[2mshade inverts vs grid\033[0m");
    cup(EDY + 8, pc);    obs("\033[2m(game uses reverse video)\033[0m");

    cup(EDY + GH + 2, EDX);
    obs("\033[0m\033[K");
    if (status) { obs("\033[1m"); obs(status); obs("\033[0m"); }
}

static void ed_cell(int g, int y, int x, int cur)
{
    int on = gly[g][y][x];
    cup(EDY + y, EDX + x * 2);
    if (cur) {                    /* bold DEC diamonds; reverse keeps on/off */
        obs(on ? "\033[1;7m" : "\033[1m");
        obs("\033(0``\033(B\033[0m");
        return;
    }
    if (on) obs("\033[7m  \033[0m");
    else    obs("\033[90m..\033[0m");
}

static void ed_full(int g, int cy, int cx)
{
    int y, x;
    static const char *hx = "0123456789ABCDEF";
    obs("\033[2J\033[H\033[0m");
    cup(1, 3);
    obs("\033[1mEdit "); obs(lbl(g)); obs("\033[0m");
    help_line("arrows move   space toggle   i invert   c clear   s save   Esc back");
    cup(EDY - 1, EDX);
    for (x = 0; x < GW; x++) { obc(' '); obc(hx[x]); }
    for (y = 0; y < GH; y++) {
        cup(EDY + y, EDX - 2);
        obc(hx[y]);
        for (x = 0; x < GW; x++) ed_cell(g, y, x, y == cy && x == cx);
    }
    ed_preview(g, NULL);
    obflush();
}

static void edit(int g)
{
    int cy = 0, cx = 0, oy, ox, dirty = 0;
    unsigned char snap[GH][GW];
    memcpy(snap, gly[g], sizeof snap);            /* last-saved state, for discard */
    ed_full(g, cy, cx);

    for (;;) {
        int k = getkey();
        if (k < 0) return;                        /* EOF / closed input */
        oy = cy; ox = cx;
        switch (k) {
            case K_UP:    case 'k': cy = (cy + GH - 1) % GH; break;
            case K_DOWN:  case 'j': cy = (cy + 1) % GH; break;
            case K_LEFT:  case 'h': cx = (cx + GW - 1) % GW; break;
            case K_RIGHT: case 'l': cx = (cx + 1) % GW; break;
            case ' ':
                gly[g][cy][cx] ^= 1;
                dirty = 1;
                ed_cell(g, cy, cx, 1);
                ed_preview(g, "modified (unsaved)");
                obflush();
                continue;
            case 'i': {
                int y, x;
                for (y = 0; y < GH; y++) for (x = 0; x < GW; x++) gly[g][y][x] ^= 1;
                dirty = 1; ed_full(g, cy, cx); ed_preview(g, "inverted (unsaved)"); obflush();
                continue;
            }
            case 'c':
                memset(gly[g], 0, sizeof gly[g]);
                dirty = 1; ed_full(g, cy, cx); ed_preview(g, "cleared (unsaved)"); obflush();
                continue;
            case 's':
                if (save(path)) { memcpy(snap, gly[g], sizeof snap); dirty = 0; }
                ed_preview(g, dirty ? "SAVE FAILED" : "saved");
                obflush();
                continue;
            case 'q':
            case K_ESC:
            case K_ENTER:
                if (dirty) {
                    ed_preview(g, "unsaved changes - s to save, Esc again to discard");
                    obflush();
                    k = getkey();
                    if (k != K_ESC && k != 'q') continue;
                    memcpy(gly[g], snap, sizeof snap);   /* discard: revert */
                }
                return;
            default:
                continue;
        }
        ed_cell(g, oy, ox, 0);
        ed_cell(g, cy, cx, 1);
        obflush();
    }
}

/* ---- self-test (no terminal): re-emit parsed file to stdout --------------- */

static int selftest(void)
{
    emit(stdout);
    fprintf(stderr, "parsed %d glyph(s); params=%s dscs='%s'\n", ng, params, dscs);
    return 0;
}

/* ---- main ----------------------------------------------------------------- */

int main(int argc, char **argv)
{
    int check = 0, i;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-c")) check = 1;
        else if (!strcmp(argv[i], "-w") && i + 1 < argc) PW = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-y") && i + 1 < argc) PH = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) {
            int t = atoi(argv[++i]);
            if (t == 320) { PW = 15; PH = 12; }
            else if (t == 340) { PW = 10; PH = 20; }
            else { PW = 10; PH = 16; }
        } else if (argv[i][0] != '-') snprintf(path, sizeof path, "%s", argv[i]);
        else { fprintf(stderr, "usage: %s [-c] [-w W] [-y H] [-t 320|340|420] tiles-PP.vtfont\n", argv[0]); return 2; }
    }
    if (!path[0]) snprintf(path, sizeof path, "tiles-00.vtfont");   /* first page */
    if (PW < 1 || PW > 16) PW = 10;
    if (PH < 1 || PH > 32) PH = 16;

    if (!load(path)) { fprintf(stderr, "%s: cannot load\n", path); return 1; }
    if (!ng) { fprintf(stderr, "%s: no glyphs\n", path); return 1; }
    if (check) return selftest();

    traw();
    for (;;) {
        int g = browse();
        if (g < 0) break;
        edit(g);
    }
    return 0;
}
