/* vt_minimap.c  --  the overview map panel + data overlays.
 *
 * Reuses the engine's overlay classification (g_map.c: GetCI thresholds, the
 * VAL_* levels, and the reduced-resolution arrays PopDensity/CrimeMem/
 * PollutionMem/LandValueMem/TrfDensity/RateOGMem/PowerMap), rendered as a
 * compressed character grid: overlay intensity as a character ramp (bold for
 * hot values, reverse video for the peak), the base map as tiny tile-class
 * marks (water '~', trees '^', transit '+', zone letters).
 *
 * The panel appears on the right when the terminal is wide enough; on a
 * narrow terminal it is drawn as a centered full overlay after the editor.
 * Cycled with the 'm' key: off -> All -> ... -> off.
 */

#include "sim.h"
#include "vt.h"

/* VAL_* levels (from g_map.c) */
#define VAL_NONE 0
#define VAL_LOW 1
#define VAL_MEDIUM 2
#define VAL_HIGH 3
#define VAL_VERYHIGH 4
#define VAL_PLUS 5
#define VAL_VERYPLUS 6
#define VAL_MINUS 7
#define VAL_VERYMINUS 8
/* power-grid pseudo-levels (PRMAP) */
#define POW_ON 9
#define POW_COND 10
#define POW_OFF 11

/* VAL_* -> intensity ramp character + attributes */
static char val_ch[12] = {
  ' ', '.', ':', '*', '@',	/* NONE LOW MEDIUM HIGH VERYHIGH */
  '+', '#', '-', '=',		/* PLUS VERYPLUS MINUS VERYMINUS */
  '#', '+', 'x'			/* POW_ON POW_COND POW_OFF */
};
static unsigned char val_attr[12] = {
  0, 0, 0, VA_BOLD, VA_BOLD | VA_REV,
  0, VA_BOLD, 0, VA_BOLD,
  VA_BOLD, 0, VA_BOLD | VA_REV
};

static short
get_ci(short x)
{
  if (x < 50)  return VAL_NONE;
  if (x < 100) return VAL_LOW;
  if (x < 150) return VAL_MEDIUM;
  if (x < 200) return VAL_HIGH;
  return VAL_VERYHIGH;
}

/* the overlay modes we cycle through (engine map_state constants) */
static struct { int state; char *label; } modes[] = {
  { ALMAP, "All"          },
  { PDMAP, "Population"   },
  { RGMAP, "Growth Rate"  },
  { TDMAP, "Traffic"      },
  { PLMAP, "Pollution"    },
  { CRMAP, "Crime"        },
  { LVMAP, "Land Value"   },
  { PRMAP, "Power Grid"   },
  { FIMAP, "Fire Cover"   },
  { POMAP, "Police Cover" }
};
#define NMODES ((int)(sizeof(modes) / sizeof(modes[0])))

static int MinimapMode = -1;		/* -1 = off, else index into modes[] */

int
vt_minimap_on(void)
{
  return MinimapMode >= 0;
}

/* 'm' key: advance off -> mode0 -> ... -> last -> off */
void
vt_minimap_cycle(void)
{
  MinimapMode++;
  if (MinimapMode >= NMODES) MinimapMode = -1;
}

void
vt_minimap_close(void)
{
  MinimapMode = -1;
}

/* overlay level for a tile: a VAL_ or POW_ level, or -1 = show the base tile */
static int
overlay_val(int state, int tx, int ty)
{
  int hx = tx >> 1, hy = ty >> 1;	/* half-res arrays */
  int sx = tx >> 3, sy = ty >> 3;	/* eighth-res arrays */
  int z, t;

  switch (state) {
  case PDMAP: return get_ci(PopDensity[hx][hy]);
  case TDMAP: return get_ci(TrfDensity[hx][hy]);
  case PLMAP: return get_ci(10 + PollutionMem[hx][hy]);
  case CRMAP: return get_ci(CrimeMem[hx][hy]);
  case LVMAP: return get_ci(LandValueMem[hx][hy]);
  case FIMAP: return get_ci(FireRate[sx][sy]);
  case POMAP: return get_ci(PoliceMapEffect[sx][sy]);
  case RGMAP:
    z = RateOGMem[sx][sy];
    if (z > 100) return VAL_VERYPLUS;
    if (z > 20) return VAL_PLUS;
    if (z < -100) return VAL_VERYMINUS;
    if (z < -20) return VAL_MINUS;
    return VAL_NONE;
  case PRMAP:
    t = Map[tx][ty];
    if (!(t & ZONEBIT) && !(t & CONDBIT)) return -1;
    if (t & PWRBIT) return POW_ON;			/* powered */
    if (t & CONDBIT) return POW_COND;			/* conductive */
    return POW_OFF;					/* unpowered */
  }
  return -1;			/* ALMAP: base only */
}

/* last-drawn map grid geometry, for the viewport cue */
static int GTop, GLeft, GW, GH;

/* One compressed map cell: the overlay as a character intensity ramp, the
 * base map as tiny tile classes. */
static void
grid_cell(int y, int x, int v, int tx, int ty)
{
  int t, ch = ' ', attr = 0;

  if (v > 0) {
    vt_put(y, x, val_ch[v], VT_CS_ASCII, val_attr[v]);
    return;
  }
  t = Map[tx][ty] & LOMASK;
  if (t >= RIVER && t <= LASTRIVEDGE)              ch = '~';
  else if (t >= TREEBASE && t <= WOODS5)           ch = '^';
  else if (t >= ROADBASE && t <= LASTROAD)         ch = '+';
  else if (t >= POWERBASE && t <= LASTPOWER)       ch = '=';
  else if (t >= RAILBASE && t <= LASTRAIL)         ch = '+';
  else if (t >= RESBASE && t < COMBASE)            ch = 'r';
  else if (t >= COMBASE && t < INDBASE)            ch = 'c';
  else if (t >= INDBASE && t < PORTBASE)           ch = 'i';
  else if (t >= PORTBASE && t <= LASTPOWERPLANT) { ch = '#'; attr = VA_BOLD; }
  else if (t >= FIRESTBASE && t <= POLICESTATION)  ch = '#';
  else if (t >= FIREBASE && t <= LASTFIRE)       { ch = '!'; attr = VA_BOLD | VA_REV; }
  vt_put(y, x, ch, VT_CS_ASCII, attr);
}

/* Editor viewport cue: bold '+' corners over the grid.  The editor's extents
 * are recomputed from the layout formula (vt_draw_editor, vt_render.c) with
 * the MinimapW we just set, because the minimap draws before the editor and
 * the EdW/EdH globals still hold the previous frame's values. */
static void
viewport_cue(void)
{
  int ew = ScrW - ToolbarW - MinimapW - 1;
  int eh = ScrH - 2;
  int vt = ew / 2;			/* visible tiles per row */
  int x0 = ViewPanX * GW / WORLD_X;
  int y0 = ViewPanY * GH / WORLD_Y;
  int x1 = (ViewPanX + vt) * GW / WORLD_X - 1;
  int y1 = (ViewPanY + eh) * GH / WORLD_Y - 1;

  if (x1 >= GW) x1 = GW - 1;
  if (y1 >= GH) y1 = GH - 1;
  if (x1 < x0) x1 = x0;
  if (y1 < y0) y1 = y0;
  vt_put(GTop + y0, GLeft + x0, '+', VT_CS_ASCII, VA_BOLD);
  vt_put(GTop + y0, GLeft + x1, '+', VT_CS_ASCII, VA_BOLD);
  vt_put(GTop + y1, GLeft + x0, '+', VT_CS_ASCII, VA_BOLD);
  vt_put(GTop + y1, GLeft + x1, '+', VT_CS_ASCII, VA_BOLD);
}

/*
 * Panel layout: a line-graphics frame; the title (current mode name) sits in
 * the top border, the cycle hint in the bottom border, and the compressed
 * map grid fills the interior with the whole world always visible.
 */
static void
draw_grid(int top, int left, int w, int h)
{
  int iw = w - 2, ih = h - 2;
  int sx, sy, tx, ty, v;
  int state = modes[MinimapMode].state;
  char title[48];

  if (iw < 4 || ih < 3) return;
  GTop = top + 1; GLeft = left + 1; GW = iw; GH = ih;

  vt_frame(top, left, w, h, 0);
  sprintf(title, " Map: %s ", modes[MinimapMode].label);
  vt_putn(top, left + 2, title, w - 4, VA_BOLD);
  vt_putn(top + h - 1, left + 2, " [m] cycle ", w - 4, 0);

  for (sy = 0; sy < ih; sy++) {
    ty = sy * WORLD_Y / ih;
    if (ty >= WORLD_Y) ty = WORLD_Y - 1;
    for (sx = 0; sx < iw; sx++) {
      tx = sx * WORLD_X / iw;
      if (tx >= WORLD_X) tx = WORLD_X - 1;
      v = overlay_val(state, tx, ty);
      grid_cell(top + 1 + sy, left + 1 + sx, v, tx, ty);
    }
  }

  viewport_cue();
}

/*
 * Public entry: lay out and draw the minimap if active.  Sets MinimapW so the
 * editor viewport shrinks to make room (side panel) when the terminal is wide.
 * On a narrow terminal the panel is a centered overlay ON TOP of the editor,
 * so it cannot be painted here (the editor draws after us and would repaint
 * over it); vt_draw_minimap_late() draws it once the editor is done.
 */
static int LatePending;

void
vt_draw_minimap(void)
{
  int pw, ph;

  MinimapW = 0;
  LatePending = 0;
  if (MinimapMode < 0) return;

  if (ScrW >= 70) {
    /* side panel on the right */
    pw = ScrW / 3;
    if (pw > 44) pw = 44;
    if (pw < 22) pw = 22;
    MinimapW = pw;
    ph = ScrH - 2;			/* menu (1) + status line (1) */
    draw_grid(1, ScrW - pw, pw, ph);
  } else {
    LatePending = 1;
  }
}

void
vt_draw_minimap_late(void)
{
  int pw, ph;

  if (!LatePending) return;

  /* narrow terminal: centered overlay over the editor */
  pw = ScrW - 2;
  ph = ScrH - 5;
  if (ph < 5) ph = 5;
  draw_grid(1, 1, pw, ph);
}
