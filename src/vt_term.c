/* vt_term.c  --  raw-escape terminal backend for VT City.
 *
 * Talks straight to a DEC VT300-series (or later) terminal: locking-shift
 * charset switching (G0 ASCII / G1 DRCS / G2 DEC Special Graphics), a diffed
 * cell buffer so each frame sends only what changed, and a STREAMING SOFT
 * FONT: the terminal's 94 DRCS slots are managed as a glyph cache, and the
 * original Micropolis tile bitmaps (vt_tiles.h) are downloaded on demand,
 * one DECDLD character at a time, as the map scrolls.  A cell whose glyph
 * has not arrived yet borrows the visually closest glyph currently resident
 * and is repainted when the real one lands, so the screen converges to
 * pixel-exact original art within a moment.
 *
 * Glyph geometry: one 16x16 map tile is two 8x16 half-tile characters --
 * a 1:1 pixel copy on the VT420 class and on PC emulators (whose cells are
 * 8x16); the VT340 stretches to 8x20 rows, the VT320 resamples into its
 * 15x12 cell.
 *
 * Terminal session:
 *   S7C1T, hide cursor, autowrap off, 80 columns, DA1 (needs feature 7 =
 *   soft fonts), DA2 (model id picks the glyph geometry),
 *   ESC ) SP @  (G1 = the soft font),  ESC * 0  (G2 = special graphics).
 */

#include "sim.h"
#include "vt.h"
#define VT_TILE_DATA
#include "vt_tiles.h"

#include <termios.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/time.h>
#include <errno.h>

#define VT_MAXH 64
#define VT_MAXW 160
#define NSLOT 94

int ScrH = 24, ScrW = 80;
int VtHeadless = 0;

typedef struct {
  unsigned short ch;			/* ASCII/GFX char, or DRCS half id */
  unsigned char cs, attr;
  char prev;				/* ASCII approximation for vt_shot */
} VCell;

static VCell Cur[VT_MAXH][VT_MAXW];	/* semantic cells (DRCS ch = half id) */
static VCell Res[VT_MAXH][VT_MAXW];	/* resolved cells (DRCS ch = slot char) */
static VCell Sent[VT_MAXH][VT_MAXW];	/* what the terminal currently shows */
static int NeedFull = 1;
static struct termios SavedTio;
static int TioSaved = 0;

/* glyph geometry, chosen from the terminal model */
static int GlyphW = 8, GlyphH = 16;

/* ---- glyph cache ------------------------------------------------------------ */

static short SlotKey[NSLOT];		/* resident half id per slot, -1 free */
static long SlotAge[NSLOT];		/* last frame the slot was displayed */
static short KeySlot[VT_NHALF];		/* half id -> slot, -1 not resident */
static long FrameNo = 0;

static void
cache_reset(void)
{
  int i;
  for (i = 0; i < NSLOT; i++) SlotKey[i] = -1;
  for (i = 0; i < VT_NHALF; i++) KeySlot[i] = -1;
}

/* ---- output buffering ------------------------------------------------------ */

static char Out[16384];
static int OutLen = 0;
static long FlushMs = 0;		/* wall time spent in the last present */

static void
oflush(void)
{
  struct timeval t0, t1;
  int off = 0, n;

  gettimeofday(&t0, NULL);
  while (off < OutLen) {
    n = (int)write(STDOUT_FILENO, Out + off, (size_t)(OutLen - off));
    if (n < 0) {
      if (errno == EINTR || errno == EAGAIN) continue;
      break;
    }
    off += n;
  }
  gettimeofday(&t1, NULL);
  FlushMs += (t1.tv_sec - t0.tv_sec) * 1000L + (t1.tv_usec - t0.tv_usec) / 1000L;
  OutLen = 0;
}

/* 1 when recent frames were line-bound (slow serial link): expensive visual
 * effects like the earthquake screen shake should degrade gracefully */
int
vt_line_slow(void)
{
  return FlushMs > 150;
}

static void
outs(const char *s)
{
  int len = (int)strlen(s);
  if (OutLen + len > (int)sizeof(Out)) oflush();
  memcpy(Out + OutLen, s, (size_t)len);
  OutLen += len;
}

static void
outc(int c)
{
  if (OutLen + 1 > (int)sizeof(Out)) oflush();
  Out[OutLen++] = (char)c;
}

/* ---- input ------------------------------------------------------------------ */

static int
inbyte(int wait_ms)
{
  fd_set fds;
  struct timeval tv;
  unsigned char b;
  int r;

  FD_ZERO(&fds);
  FD_SET(STDIN_FILENO, &fds);
  tv.tv_sec = wait_ms / 1000;
  tv.tv_usec = (wait_ms % 1000) * 1000;
  r = select(STDIN_FILENO + 1, &fds, NULL, NULL, wait_ms < 0 ? NULL : &tv);
  if (r <= 0) return -1;
  if (read(STDIN_FILENO, &b, 1) != 1) return -1;
  return b;
}

/* Next byte of an escape sequence: XON/XOFF bytes the terminal may inject
 * mid-sequence for flow control are transparently skipped. */
static int
seqbyte(void)
{
  int c;
  do {
    c = inbyte(50);
  } while (c == 0x11 || c == 0x13);
  return c;
}

/* Decode one key.  Handles CSI (7-bit ESC [ and 8-bit 0x9B) and SS3 arrow
 * and function key reports; a lone Esc (no follow-up byte) is the menu key.
 * Malformed or unknown reports are consumed through their final byte so the
 * tail is never delivered as spurious keystrokes. */
int
vt_getkey(int wait_ms)
{
  int c, fin, n;
  char num[8];

  do {
    c = inbyte(wait_ms);
  } while (c == 0x11 || c == 0x13);	/* flow-control noise */
  if (c < 0) return VK_NONE;

  if (c == 0x9b) goto csi;		/* 8-bit CSI */
  if (c != 27) return c;

  c = seqbyte();			/* Esc alone = menu */
  if (c < 0) return VK_ESC;
  if (c == 'O') {			/* SS3: application arrows, PF keys */
    c = seqbyte();
    switch (c) {
    case 'A': return VK_UP;
    case 'B': return VK_DOWN;
    case 'C': return VK_RIGHT;
    case 'D': return VK_LEFT;
    }
    return VK_NONE;
  }
  if (c != '[') return VK_ESC;
csi:
  n = 0;
  num[0] = 0;
  for (;;) {
    fin = seqbyte();
    if (fin < 0) return VK_NONE;
    if (fin >= '0' && fin <= '9') {
      if (n < (int)sizeof(num) - 1) { num[n++] = (char)fin; num[n] = 0; }
      continue;
    }
    if (fin == ';') { n = 0; num[0] = 0; continue; }	/* keep last param */
    if (fin >= 0x20 && fin <= 0x3f) continue;	/* prefixes, intermediates */
    if (fin >= 0x40 && fin <= 0x7e) break;	/* the final byte */
    return VK_NONE;			/* control byte: sequence aborted */
  }
  switch (fin) {
  case 'A': return VK_UP;
  case 'B': return VK_DOWN;
  case 'C': return VK_RIGHT;
  case 'D': return VK_LEFT;
  case '~':
    switch (atoi(num)) {
    case 21: return VK_F10;		/* F10 */
    case 29: return VK_F10;		/* Do */
    }
    return VK_NONE;
  }
  return VK_NONE;
}

/* ---- startup probes --------------------------------------------------------- */

/* Read a terminal report until final byte `fin`, with timeout; returns the
 * collected bytes in buf (0-terminated). */
static int
read_report(char *buf, int buflen, int fin, int wait_ms)
{
  int c, n = 0;

  for (;;) {
    c = inbyte(wait_ms);
    if (c < 0) return 0;
    if (n < buflen - 1) buf[n++] = (char)c;
    if (c == fin) break;
  }
  buf[n] = 0;
  return 1;
}

/* DA1: ESC [ ? p1 ; ... c   -> 1 if parameter `feat` is present */
static int
da1_has_feature(const char *rep, int feat)
{
  const char *p = strchr(rep, '?');
  int v = 0;

  if (!p) return 0;
  for (p++; ; p++) {
    if (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); continue; }
    if (v == feat) return 1;
    v = 0;
    if (*p != ';') break;
  }
  return 0;
}

/* DA2: ESC [ > id ; fw ; kb c  -> model id, or -1 */
static int
da2_model(const char *rep)
{
  const char *p = strchr(rep, '>');
  if (!p) return -1;
  return atoi(p + 1);
}

/* Glyph geometry by terminal model; 0 = VT2xx (unsupported).  The default
 * width fills the whole character cell so adjacent tiles touch seamlessly
 * (a narrower glyph is padded with blank columns by the terminal); the -w
 * flag overrides it to match an emulator's real pixel grid -- e.g. -w 8 on
 * an emulator with 8x16 cells shows the tile art as an exact 1:1 copy. */
static int
geometry_for_model(int id, int *w, int *h)
{
  switch (id) {
  case 1: case 2:			/* VT220/VT240: 8x10 cells, no good */
    return 0;
  case 24: case 42:			/* VT320, VT1000: 15x12 cell */
    *w = 15; *h = 12; return 1;
  case 18: case 19:			/* VT330/VT340: 10x20 cell */
    *w = 10; *h = 20; return 1;
  case 32: case 44:			/* VT382: 12x30 cell */
    *w = 12; *h = 30; return 1;
  default:				/* VT420/510/520, PC emulators */
    *w = 10; *h = 16; return 1;
  }
}

static void
set_geometry_sel(int sel)
{
  if (sel == 320)      { GlyphW = 15; GlyphH = 12; }
  else if (sel == 330 || sel == 340) { GlyphW = 10; GlyphH = 20; }
  else                 { GlyphW = 10; GlyphH = 16; }
}

static void
screen_size(void)
{
  struct winsize ws;
  char rep[64];
  int r, c;

  if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
    ScrW = ws.ws_col;
    ScrH = ws.ws_row;
  } else {
    /* serial line: park the cursor far away and ask where it ended up */
    outs("\0337\033[999;999H\033[6n");
    oflush();
    if (read_report(rep, sizeof rep, 'R', 2000) &&
	sscanf(strchr(rep, '[') ? strchr(rep, '[') + 1 : "", "%d;%d", &r, &c) == 2) {
      ScrH = r;
      ScrW = c;
    }
    outs("\0338");
  }
  if (ScrW > VT_MAXW) ScrW = VT_MAXW;
  if (ScrH > VT_MAXH) ScrH = VT_MAXH;
  if (ScrW < 40) ScrW = 40;
  if (ScrH < 10) ScrH = 10;
}

static void
on_fatal_signal(int sig)
{
  vt_close();
  _exit(1);
}

static volatile int Winched = 0;

static void
on_winch(int sig)
{
  Winched = 1;
}

void
vt_open(int fontsel, int gwidth, int noquery)
{
  struct termios tio;
  char rep[256];

  if (VtHeadless) return;

  tcgetattr(STDIN_FILENO, &SavedTio);
  TioSaved = 1;
  tio = SavedTio;
  tio.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
  /* IXON stays ON: the terminal's XOFF must pause our output, or a DECDLD
   * burst overruns the input silo on a real serial line (and Hold Screen
   * would corrupt the session).  Our output never contains 0x11/0x13. */
  tio.c_iflag &= ~(ICRNL | INLCR);
  tio.c_cc[VMIN] = 1;
  tio.c_cc[VTIME] = 0;
  tcsetattr(STDIN_FILENO, TCSAFLUSH, &tio);

  signal(SIGTERM, on_fatal_signal);	/* restore the terminal if killed */
  signal(SIGHUP, on_fatal_signal);
  signal(SIGQUIT, on_fatal_signal);
  signal(SIGINT, on_fatal_signal);	/* ISIG is off; this is kill -INT */
#ifdef SIGWINCH
  signal(SIGWINCH, on_winch);
#endif

  cache_reset();
  outs("\033 F");			/* S7C1T: 7-bit C1 replies */
  outs("\033[?25l");			/* hide cursor */
  outs("\033[?7l");			/* autowrap off */
  outs("\033[?3l");			/* 80 columns (the font is Pss=80) */
  outs("\033[m\033[2J\033[H");

  screen_size();

  if (fontsel) {
    set_geometry_sel(fontsel);
  } else if (!noquery) {
    outs("\033[c");			/* DA1 */
    oflush();
    if (read_report(rep, sizeof rep, 'c', 2000)) {
      if (!da1_has_feature(rep, 7)) {
	vt_close();
	fprintf(stderr,
	  "vtcity: this terminal does not report DRCS soft-font support\n"
	  "        (DA1 feature 7).  A DEC VT320/330/340/420/520 or an\n"
	  "        emulator with DECDLD support is required.\n"
	  "        Use -t 320|340|420 to force a font and try anyway.\n");
	exit(1);
      }
      outs("\033[>c");			/* DA2: model id */
      oflush();
      if (read_report(rep, sizeof rep, 'c', 1000)) {
	if (!geometry_for_model(da2_model(rep), &GlyphW, &GlyphH)) {
	  vt_close();
	  fprintf(stderr,
	    "vtcity: VT2xx terminals only load 8x10 soft fonts, which are\n"
	    "        too small for the tile set.  A VT320 or later is needed.\n");
	  exit(1);
	}
      }
    }
  }

  if (gwidth >= 5 && gwidth <= 15)
    GlyphW = gwidth;			/* -w: match the emulator's pixel grid */

  /* erase any resident soft font, then designate the (empty) set; glyphs
   * stream in with the first frame */
  outs("\033P0;0;2{ @\033\\");
  outs("\033) @");			/* G1 = DRCS " @" */
  outs("\033*0");			/* G2 = DEC Special Graphics */
  outs("\017");				/* GL = G0 (ASCII) */

  outs("\033[6n");			/* sync barrier */
  oflush();
  read_report(rep, sizeof rep, 'R', 4000);

  outs("\033[2J\033[H");
  oflush();
  vt_repaint();
}

void
vt_close(void)
{
  if (VtHeadless) return;
  outs("\017\033[m\033[2J\033[H");	/* SI, plain video, clear */
  outs("\033P0;0;2{ @\033\\");		/* erase the soft font from the terminal */
  outs("\033)B");			/* G1 back to ASCII */
  outs("\033*<");			/* G2 back to user-preference suppl. */
  outs("\033[?7h\033[?25h");		/* autowrap + cursor back on */
  oflush();
  if (TioSaved) tcsetattr(STDIN_FILENO, TCSAFLUSH, &SavedTio);
}

void
vt_bell(void)
{
  if (VtHeadless) return;
  outc(7);
}

/* ---- cell buffer ------------------------------------------------------------ */

void
vt_repaint(void)
{
  NeedFull = 1;
}

void
vt_put(int y, int x, int ch, int cs, int attr)
{
  VCell *c;

  if (y < 0 || y >= ScrH || x < 0 || x >= ScrW) return;
  c = &Cur[y][x];
  c->ch = (unsigned short)ch;
  c->cs = (unsigned char)cs;
  c->attr = (unsigned char)attr;
  if (cs == VT_CS_ASCII) {
    c->prev = (char)((ch >= 32 && ch < 127) ? ch : '?');
  } else if (cs == VT_CS_GFX) {
    switch (ch) {
    case VG_HLINE: c->prev = '-'; break;
    case VG_VLINE: c->prev = '|'; break;
    case VG_CKBOARD: c->prev = '#'; break;
    default: c->prev = '+'; break;
    }
  } else {
    c->prev = '?';
  }
}

void
vt_puts(int y, int x, const char *s, int attr)
{
  for (; *s; s++, x++) vt_put(y, x, (unsigned char)*s, VT_CS_ASCII, attr);
}

void
vt_putn(int y, int x, const char *s, int n, int attr)
{
  for (; *s && n > 0; s++, x++, n--)
    vt_put(y, x, (unsigned char)*s, VT_CS_ASCII, attr);
}

void
vt_fill(int y, int x, int w, int h, int ch, int cs, int attr)
{
  int i, j;
  for (j = 0; j < h; j++)
    for (i = 0; i < w; i++)
      vt_put(y + j, x + i, ch, cs, attr);
}

/* dialog frame: border in DEC line graphics, interior cleared */
void
vt_frame(int y, int x, int w, int h, int attr)
{
  int i;

  if (w < 2 || h < 2) return;
  vt_fill(y + 1, x + 1, w - 2, h - 2, ' ', VT_CS_ASCII, attr);
  vt_put(y, x, VG_ULC, VT_CS_GFX, attr);
  vt_put(y, x + w - 1, VG_URC, VT_CS_GFX, attr);
  vt_put(y + h - 1, x, VG_LLC, VT_CS_GFX, attr);
  vt_put(y + h - 1, x + w - 1, VG_LRC, VT_CS_GFX, attr);
  for (i = 1; i < w - 1; i++) {
    vt_put(y, x + i, VG_HLINE, VT_CS_GFX, attr);
    vt_put(y + h - 1, x + i, VG_HLINE, VT_CS_GFX, attr);
  }
  for (i = 1; i < h - 1; i++) {
    vt_put(y + i, x, VG_VLINE, VT_CS_GFX, attr);
    vt_put(y + i, x + w - 1, VG_VLINE, VT_CS_GFX, attr);
  }
}

/* one map tile: two half-tile cells carrying the ORIGINAL bitmap art.
 * The cell stores the half id; vt_present maps ids to cache slots.
 * Tiles render in reverse video: the art is black ink on white ground
 * (like the original game), so lit cell background is the paper and the
 * glyph pixels are the ink -- dirt shows as white with black dots. */
void
vt_tile(int y, int x, int tile, int attr)
{
  int s;

  attr ^= VA_REV;
  if (tile < 0 || tile >= VT_NALLTILE) tile = 0;
  for (s = 0; s < 2; s++) {
    VCell *c;
    if (y < 0 || y >= ScrH || x + s < 0 || x + s >= ScrW) continue;
    c = &Cur[y][x + s];
    c->ch = (unsigned short)VtHalfAlias[tile * 2 + s];
    c->cs = VT_CS_DRCS;
    c->attr = (unsigned char)attr;
    c->prev = VtTilePrev[tile][s];
  }
}

void
vt_flip_rev(int y, int x)
{
  if (y < 0 || y >= ScrH || x < 0 || x >= ScrW) return;
  Cur[y][x].attr ^= VA_REV;
}

/* ---- glyph download ---------------------------------------------------------- */

/* Geometry transform: one 8x16 half -> GlyphW x GlyphH pixels.  The tile art
 * shades every surface with period-2 dither (forest, asphalt), and nearest
 * resampling mangles such patterns into lumps -- so dithered rows/columns
 * are detected and their pattern is CONTINUED at the target size, while
 * structured art resamples centered-nearest.  At 8x16 it is an exact copy. */
static void
half_glyph(int half, unsigned char g[32][16])
{
  unsigned char s[16][8], hb[16][16];
  int t = half / 2, sd = half % 2, x, y, per;

  for (y = 0; y < 16; y++)
    for (x = 0; x < 8; x++)
      s[y][x] = (VtTileBits[t][y][sd] >> x) & 1;

  for (y = 0; y < 16; y++) {		/* horizontal: 8 -> GlyphW */
    per = s[y][0] != s[y][1];
    for (x = 0; x < 6 && per; x++)
      if (s[y][x] != s[y][x + 2]) per = 0;
    for (x = 0; x < GlyphW; x++)
      hb[y][x] = per ? (unsigned char)(s[y][0] ^ (x & 1))
		     : s[y][(2 * x + 1) * 8 / (2 * GlyphW)];
  }
  for (x = 0; x < GlyphW; x++) {	/* vertical: 16 -> GlyphH */
    per = hb[0][x] != hb[1][x];
    for (y = 0; y < 14 && per; y++)
      if (hb[y][x] != hb[y + 2][x]) per = 0;
    for (y = 0; y < GlyphH; y++)
      g[y][x] = per ? (unsigned char)(hb[0][x] ^ (y & 1))
		    : hb[(2 * y + 1) * 16 / (2 * GlyphH)][x];
  }
}

/* one-character DECDLD: define cache slot `slot` as half `half`.  The header
 * parameters are identical for every load (a changed Pcmw/Pcmh would erase
 * the whole set), only Pcn differs. */
static void
load_glyph(int slot, int half)
{
  unsigned char g[32][16];
  char hdr[48];
  int band, x, i;

  half_glyph(half, g);
  sprintf(hdr, "\033P0;%d;1;%d;0;2;%d;0{ @", slot + 1, GlyphW, GlyphH);
  outs(hdr);
  for (band = 0; band < GlyphH; band += 6) {
    if (band) outc('/');
    for (x = 0; x < GlyphW; x++) {
      int v = 0;
      for (i = 0; i < 6 && band + i < GlyphH; i++)
	if (g[band + i][x]) v |= 1 << i;
      outc(63 + v);
    }
  }
  outs("\033\\");
}

/* The closest already-resident glyph for a missing half: exhaustive hamming
 * distance over all 94 resident halves, so a building borrows the most
 * similar resident building instead of arbitrary art.  Memoized per frame
 * (FbFrame guards staleness across loads/evictions). */
static unsigned char PopCnt[256];

static int
half_dist(int a, int b)
{
  const unsigned char *ra = &VtTileBits[a / 2][0][a % 2];
  const unsigned char *rb = &VtTileBits[b / 2][0][b % 2];
  int d = 0, y;

  for (y = 0; y < 16; y++)
    d += PopCnt[ra[y * 2] ^ rb[y * 2]];
  return d;
}

static short FbSlot[VT_NHALF];
static long FbFrame[VT_NHALF];

static int
best_loaded(int half)
{
  int k, d, best = 0, bestd = 999;

  if (!PopCnt[255]) {
    for (k = 1; k < 256; k++) PopCnt[k] = PopCnt[k >> 1] + (k & 1);
  }
  if (FbFrame[half] == FrameNo) return FbSlot[half];
  for (k = 0; k < NSLOT; k++) {
    if (SlotKey[k] < 0) continue;
    d = half_dist(half, SlotKey[k]);
    if (d < bestd) { bestd = d; best = k; }
  }
  FbSlot[half] = (short)best;
  FbFrame[half] = FrameNo;
  return best;
}

/* ---- diff + emit -------------------------------------------------------------- */

static int EmAttr = -1, EmCS = -1;

static void
em_attr(int attr)
{
  char buf[24];
  int n;

  if (attr == EmAttr) return;
  n = sprintf(buf, "\033[0");
  if (attr & VA_BOLD)  n += sprintf(buf + n, ";1");
  if (attr & VA_UNDER) n += sprintf(buf + n, ";4");
  if (attr & VA_BLINK) n += sprintf(buf + n, ";5");
  if (attr & VA_REV)   n += sprintf(buf + n, ";7");
  buf[n++] = 'm';
  buf[n] = 0;
  outs(buf);
  EmAttr = attr;
}

static void
em_cs(int cs)
{
  if (cs == EmCS) return;
  if (cs == VT_CS_ASCII) outc(0x0f);	/* SI:  GL = G0 */
  else if (cs == VT_CS_DRCS) outc(0x0e);/* SO:  GL = G1 */
  else outs("\033n");			/* LS2: GL = G2 */
  EmCS = cs;
}

static void
em_cell(VCell *c)
{
  em_attr(c->attr);
  em_cs(c->cs);
  outc(c->ch);
}

/* Update the glyph cache for this frame's demand, then send everything that
 * changed.  Cache policy: glyphs already resident are pinned for the frame;
 * missing halves are ranked by how many cells want them and downloaded into
 * LRU slots, a few per frame (a full burst on the first paint), so panning
 * refines progressively instead of stalling the line. */
void
vt_present(void)
{
  static short want[VT_NHALF > 512 ? 512 : VT_NHALF];
  static short wcnt[512];
  static unsigned char pinned[NSLOT];
  int nwant = 0, budget, y, x, r, gap, i, k;
  char buf[24];

  FrameNo++;
  FlushMs = 0;				/* per-present line-time meter */

  if (VtHeadless) {
    memcpy(Sent, Cur, sizeof Sent);
    return;
  }

  if (Winched) {			/* emulator window resized */
    Winched = 0;
    screen_size();
    NeedFull = 1;
  }

  /* 1. collect demand: resident keys pin their slots, missing keys queue */
  memset(pinned, 0, sizeof pinned);
  for (y = 0; y < ScrH; y++)
    for (x = 0; x < ScrW; x++) {
      VCell *c = &Cur[y][x];
      int slot;
      if (c->cs != VT_CS_DRCS) continue;
      slot = KeySlot[c->ch];
      if (slot >= 0) {
	pinned[slot] = 1;
	SlotAge[slot] = FrameNo;
	continue;
      }
      for (i = 0; i < nwant; i++)
	if (want[i] == (short)c->ch) break;
      if (i == nwant && nwant < (int)(sizeof want / sizeof want[0]))
	wcnt[nwant] = 0, want[nwant++] = (short)c->ch;
      if (i < nwant)
	wcnt[i] += (c->attr & VA_UI) ? 100 : 1;	/* UI tiles outrank the map */
    }
  /* glyphs still on the physical screen must not be redefined */
  for (y = 0; y < ScrH; y++)
    for (x = 0; x < ScrW; x++)
      if (Sent[y][x].cs == VT_CS_DRCS && !NeedFull) {
	int slot = Sent[y][x].ch - 33;
	if (slot >= 0 && slot < NSLOT) pinned[slot] = 1;
      }

  /* 2. load the most-wanted glyphs into evictable slots.  Recently displayed
   * slots get hysteresis so an over-budget scene settles on its most common
   * art instead of thrashing the serial line; a strongly demanded glyph may
   * still steal the coldest unpinned slot. */
  budget = NeedFull ? NSLOT : 3;
  while (nwant > 0 && budget > 0) {
    int best = 0, slot = -1, cold = -1;
    long oldest = FrameNo + 1;
    for (i = 1; i < nwant; i++)
      if (wcnt[i] > wcnt[best]) best = i;
    for (k = 0; k < NSLOT; k++) {
      if (pinned[k]) continue;
      if (SlotKey[k] < 0) { slot = k; break; }
      if (SlotAge[k] < oldest) { oldest = SlotAge[k]; cold = k; }
    }
    if (slot < 0 && cold >= 0 &&
	(FrameNo - oldest > 20 || wcnt[best] >= 4))
      slot = cold;
    if (slot < 0) break;
    if (SlotKey[slot] >= 0) KeySlot[SlotKey[slot]] = -1;
    SlotKey[slot] = want[best];
    KeySlot[want[best]] = (short)slot;
    SlotAge[slot] = FrameNo;
    pinned[slot] = 1;
    load_glyph(slot, want[best]);
    budget--;
    want[best] = want[--nwant];
    wcnt[best] = wcnt[nwant];
  }

  /* 3. resolve: semantic cells -> concrete slot characters.  A borrowed
   * fallback slot is touched so it is not evicted out from under its cells. */
  memcpy(Res, Cur, sizeof Res);
  for (y = 0; y < ScrH; y++)
    for (x = 0; x < ScrW; x++) {
      VCell *c = &Res[y][x];
      int slot;
      c->attr &= ~VA_UI;		/* internal hint, never emitted */
      if (c->cs != VT_CS_DRCS) continue;
      slot = KeySlot[c->ch];
      if (slot < 0) {
	slot = best_loaded(c->ch);
	SlotAge[slot] = FrameNo;
      }
      c->ch = (unsigned short)(33 + slot);
    }

  /* 4. diff against what the terminal shows and emit */
  if (NeedFull) {
    memset(Sent, 0xff, sizeof Sent);
    outs("\033[2J");
    NeedFull = 0;
    EmAttr = -1;
    EmCS = -1;
  }
  for (y = 0; y < ScrH; y++) {
    x = 0;
    while (x < ScrW) {
      if (!memcmp(&Res[y][x], &Sent[y][x], sizeof(VCell))) { x++; continue; }
      sprintf(buf, "\033[%d;%dH", y + 1, x + 1);
      outs(buf);
      for (r = x; r < ScrW; r++) {
	if (!memcmp(&Res[y][r], &Sent[y][r], sizeof(VCell))) {
	  gap = 0;
	  while (r + gap < ScrW && gap < 6 &&
		 !memcmp(&Res[y][r + gap], &Sent[y][r + gap], sizeof(VCell)))
	    gap++;
	  if (r + gap >= ScrW || gap >= 6) break;
	}
	em_cell(&Res[y][r]);
	Sent[y][r] = Res[y][r];
      }
      x = r;
    }
  }
  /* leave the terminal in a tame state between frames */
  em_attr(0);
  em_cs(VT_CS_ASCII);
  oflush();
}

/* ---- screenshot (headless testing) -------------------------------------------- */

void
vt_shot(const char *path)
{
  FILE *f = fopen(path, "w");
  int y, x;

  if (!f) return;
  for (y = 0; y < ScrH; y++) {
    for (x = 0; x < ScrW; x++) {
      int c = Cur[y][x].prev;
      if (c < 32 || c > 126) c = ' ';
      fputc(c, f);
    }
    fputc('\n', f);
  }
  fclose(f);
}
