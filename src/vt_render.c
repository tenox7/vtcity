/* vt_render.c  --  editor viewport rendering for VT City.
 *
 * Every map cell shows the ORIGINAL Micropolis tile bitmap: the decode
 * follows MemDrawBeegMapRect (g_bigmap.c) -- strip the flag bits and
 * substitute the lightning bolt on unpowered zone centers -- then animation
 * frames are folded to a canonical tile so the glyph cache stays stable
 * across ticks (fire, the bolt, and explosions blink in hardware instead),
 * and vt_tile() hands the tile art to the streaming soft font in vt_term.c.
 */

#include "sim.h"
#include "vt.h"
#include "vt_tiles.h"

static void vt_draw_sprites(void);

/* Earthquake screen-shake (engine callbacks; ShakeNow counts frames down). */
void DoEarthQuake(void)   { ShakeNow = 40; }
void StopEarthquake(void) { ShakeNow = 0; }

/* Fold animation frames to one representative so a cell's cache key does not
 * change every tick.  Light and heavy traffic keep distinct art; the four
 * phase banks fold together.  Ranges from animtab.h / sim.h. */
static int
canon_tile(int t)
{
  if (t >= FIREBASE && t <= LASTFIRE) return FIREBASE;
  if (t >= LTRFBASE && t < HTRFBASE) return LTRFBASE + (t - LTRFBASE) % 16;
  if (t >= HTRFBASE && t <= LASTROAD) return HTRFBASE + (t - HTRFBASE) % 16;
  if (t >= RADAR0 && t <= RADAR7) return RADAR0;
  if (t >= FOUNTAIN && t <= FOUNTAIN + 3) return FOUNTAIN;
  if (t >= 844 && t < SMOKEBASE) return 844;	/* industry flag */
  if (t >= SMOKEBASE && t < TINYEXP) return SMOKEBASE;
  if (t >= TINYEXP && t <= LASTTINYEXP) return TINYEXP;
  if (t >= 884 && t <= 931) return t - (t - 884) % 4;	/* chimney smoke */
  if (t >= FOOTBALLGAME1 && t < FOOTBALLGAME2) return FOOTBALLGAME1;
  if (t >= FOOTBALLGAME2 && t < VBRDG0) return FOOTBALLGAME2;
  if (t >= 952 && t <= 955) return 952;		/* nuclear swirl */
  return t;
}

/* Decode Map[mapx][mapy] and draw it at screen cells (y, x)..(y, x+1). */
static void
map_cell(int y, int x, int mapx, int mapy)
{
  int t = Map[mapx][mapy];
  int attr = 0;

  if ((t & LOMASK) >= TILE_COUNT) t -= TILE_COUNT;

  /* unpowered zone center: the lightning bolt, blinked by the terminal */
  if ((t & ZONEBIT) && !(t & PWRBIT)) {
    vt_tile(y, x, LIGHTNINGBOLT, VA_BLINK);
    return;
  }
  t = canon_tile(t & LOMASK);

  if (t == FIREBASE || (t >= TINYEXP && t <= LASTTINYEXP))
    attr = VA_BLINK | VA_BOLD;		/* fire burns in hardware blink */
  vt_tile(y, x, t, attr);
}

/* Editor region on screen (computed each frame; shared with vt_minimap etc). */
int EdTop = 1, EdLeft = 0, EdW = 0, EdH = 0;
int MinimapW = 0;
int ToolbarW = 12;

extern char *cityClassStr[6];		/* w_eval.c */
extern int makeDollarDecimalStr(char *numStr, char *dollarStr);

/* one RCI demand row: centre-zero gauge, demand grows right of the axis,
 * surplus left; solid reverse-video bar over a dotted track */
static void
demand_row(int y, int x, char lbl, int valve)
{
  int n = valve / 150, k;		/* full half-bar at ±600, like before */

  if (n > 4) n = 4;
  if (n < -4) n = -4;
  vt_put(y, x, lbl, VT_CS_ASCII, VA_BOLD);
  for (k = -4; k <= 4; k++)
    vt_put(y, x + 5 + k, VG_DOT, VT_CS_GFX, 0);
  vt_put(y, x + 5, VG_VLINE, VT_CS_GFX, 0);
  for (k = 1; k <= (n < 0 ? -n : n); k++)
    vt_put(y, x + 5 + (n < 0 ? -k : k), ' ', VT_CS_ASCII, VA_REV);
}

/* one info-block line, clipped to the panel (bot = first row below it) */
static void
info_line(int y, int x, char *s, int bot, int attr)
{
  if (y >= bot) return;
  vt_putn(y, x, s, ToolbarW - 2, attr);
}

/*
 * The left panel: tool grid (3 columns of tile-art buttons, selection >< )
 * and a 13-line info block -- tool name + cost, RCI demand, cursor, speed,
 * city stats.  The block is pulled up so it fits above the status line even
 * on a 24-row terminal; on short screens the tail clips, never the grid.
 */
void
vt_draw_toolbar(SimView *view)
{
  static char *spd[4] = { "Paused", "Slow", "Medium", "Fast" };
  int ngr = vt_toolbar_gridrows();
  int top = 1, height = ScrH - 2;
  int idx, r, c, iy, bot, mon;
  char cell[8], buf[40], num[32], dollars[32];

  ToolbarW = 12;
  vt_fill(top, 0, ToolbarW, height, ' ', VT_CS_ASCII, 0);

  /* the tool grid: each button is a tile of the game art -- a villa for
   * residential, a store for commercial, the plane sprite for the airport --
   * so the palette reads as little pictures.  Query has no tile and shows
   * its "?" code.  The selected button is bright, flanked by >< markers
   * (reverse video is unreadable on glyph art, and bold alone can be too
   * subtle). */
  idx = 0;
  for (r = 0; r < ngr && 1 + r < height; r++) {
    int rl = vt_toolbar_rowlen(r);
    for (c = 0; c < rl; c++, idx++) {
      int sel = (view->tool_state == vt_toolbar_state(idx));
      int tile = vt_toolbar_tile(idx);
      int bx = 1 + c * 3, by = top + 1 + r;
      if (tile >= 0) {
	vt_tile(by, bx, tile, (sel ? VA_BOLD : 0) | VA_UI);
      } else {
	sprintf(cell, "%-2s", vt_toolbar_code(idx));
	vt_putn(by, bx, cell, 2, sel ? VA_BOLD : 0);
      }
      if (sel) {
	vt_put(by, bx - 1, '>', VT_CS_ASCII, VA_BOLD);
	vt_put(by, bx + 2, '<', VT_CS_ASCII, VA_BOLD);
      }
    }
  }

  iy = top + ngr + 2;
  if (iy + 12 >= top + height) iy = top + height - 13;
  if (iy < top + ngr + 1) iy = top + ngr + 1;
  bot = top + height;

  info_line(iy, 1, vt_tool_name(view->tool_state), bot, VA_BOLD);
  sprintf(buf, "$%d", vt_tool_cost(view->tool_state));
  info_line(iy + 1, 1, buf, bot, 0);

  if (iy + 2 < bot) demand_row(iy + 2, 1, 'R', RValve);
  if (iy + 3 < bot) demand_row(iy + 3, 1, 'C', CValve);
  if (iy + 4 < bot) demand_row(iy + 4, 1, 'I', IValve);

  sprintf(buf, "@%d,%d", CursorX, CursorY);
  info_line(iy + 5, 1, buf, bot, 0);
  info_line(iy + 6, 1, spd[SimSpeed & 3], bot, 0);

  mon = (int)((CityTime % 48) >> 2);
  if (mon < 0 || mon > 11) mon = 0;
  sprintf(num, "%ld", (long)TotalFunds);
  makeDollarDecimalStr(num, dollars);

  info_line(iy + 7, 1, CityName ? CityName : "NowHere", bot, VA_BOLD);
  sprintf(buf, "%s %d", dateStr[mon],
	  (int)StartingYear + (int)(CityTime / 48));
  info_line(iy + 8, 1, buf, bot, 0);
  info_line(iy + 9, 1, dollars, bot, 0);
  sprintf(buf, "Pop:%ld", (long)CityPop);
  info_line(iy + 10, 1, buf, bot, 0);
  sprintf(buf, "Scr:%d", (int)CityScore);
  info_line(iy + 11, 1, buf, bot, 0);
  info_line(iy + 12, 1,
	    cityClassStr[(CityClass >= 0 && CityClass < 6) ? CityClass : 0],
	    bot, 0);

  /* separator between panel and map */
  for (r = 0; r < height; r++)
    vt_put(top + r, ToolbarW - 1, VG_VLINE, VT_CS_GFX, 0);
}

/*
 * Draw the editor viewport.  Row 0 = menu bar, bottom row = status line, the
 * editor fills the middle.  Panned so the cursor stays visible; the cursor
 * cell pair is drawn in reverse video.
 */
void
vt_draw_editor(SimView *view)
{
  int sy, tx, mx, my, jx = 0, jy = 0, vt, x;

  /* earthquake shake: shifting the whole view redraws every cell, so on a
   * line-bound serial link the jitter is skipped (the quake still announces
   * itself with the notice and the rubble it leaves) */
  if (ShakeNow > 0 && !vt_line_slow()) {
    jx = Rand(3) - 1;
    jy = Rand(3) - 1;
  }
  EdTop = 1;
  EdLeft = ToolbarW;
  EdH = ScrH - 2;
  EdW = ScrW - ToolbarW - MinimapW - 1;	/* -1: right scrollbar gutter */
  if (EdH < 1) EdH = 1;
  if (EdW < 2) EdW = 2;

  vt = EdW / 2;				/* visible tiles per row */
  if (vt < 1) vt = 1;

  /* keep cursor visible: scroll the pan window to contain it */
  if (CursorX < ViewPanX) ViewPanX = CursorX;
  if (CursorX >= ViewPanX + vt) ViewPanX = CursorX - vt + 1;
  if (CursorY < ViewPanY) ViewPanY = CursorY;
  if (CursorY >= ViewPanY + EdH) ViewPanY = CursorY - EdH + 1;

  if (ViewPanX > WORLD_X - vt) ViewPanX = WORLD_X - vt;
  if (ViewPanY > WORLD_Y - EdH) ViewPanY = WORLD_Y - EdH;
  if (ViewPanX < 0) ViewPanX = 0;
  if (ViewPanY < 0) ViewPanY = 0;

  for (sy = 0; sy < EdH; sy++) {
    my = ViewPanY + sy + jy;
    for (tx = 0; tx < vt; tx++) {
      mx = ViewPanX + tx + jx;
      if (mx >= 0 && mx < WORLD_X && my >= 0 && my < WORLD_Y)
	map_cell(EdTop + sy, EdLeft + tx * 2, mx, my);
      else
	vt_fill(EdTop + sy, EdLeft + tx * 2, 2, 1, ' ', VT_CS_ASCII, VA_REV);
    }
    for (x = EdLeft + vt * 2; x < EdLeft + EdW; x++)
      vt_put(EdTop + sy, x, ' ', VT_CS_ASCII, VA_REV);	/* ragged right edge */
  }

  vt_draw_sprites();

  /* cursor: reverse the tile pair (drawn after sprites so it stays visible) */
  tx = CursorX - ViewPanX - jx;
  sy = CursorY - ViewPanY - jy;
  if (tx >= 0 && tx < vt && sy >= 0 && sy < EdH) {
    vt_flip_rev(EdTop + sy, EdLeft + tx * 2);
    vt_flip_rev(EdTop + sy, EdLeft + tx * 2 + 1);
  }

  /* vertical scroll thumb in the right gutter */
  x = EdLeft + EdW;
  if (x < ScrW) {
    int t0 = 0, tl = EdH;
    if (EdH < WORLD_Y) {
      tl = EdH * EdH / WORLD_Y;
      if (tl < 1) tl = 1;
      t0 = (EdH - tl) * ViewPanY / (WORLD_Y - EdH);
    }
    for (sy = 0; sy < EdH; sy++)
      vt_put(EdTop + sy, x, ' ', VT_CS_ASCII,
	     (sy >= t0 && sy < t0 + tl) ? VA_REV : 0);
  }
}

/* Sprite tile (the 16x16 thresholded object art appended after the map
 * tiles) by type: TRA COP AIR SHI GOD TOR EXP BUS = 1..8. */
static int
sprite_tile(int type, int *attr)
{
  *attr = 0;
  switch (type) {
  case TRA: return VT_NTILE + 0;
  case COP: return VT_NTILE + 1;
  case AIR: return VT_NTILE + 2;
  case SHI: return VT_NTILE + 3;
  case GOD: *attr = VA_BOLD; return VT_NTILE + 4;
  case TOR: return VT_NTILE + 5;
  case EXP: *attr = VA_BLINK | VA_BOLD; return TINYEXP;
  case BUS: return VT_NTILE + 0;
  }
  return VT_NTILE + 0;
}

/* Draw active sprites (moving objects) over the tile layer. */
static void
vt_draw_sprites(void)
{
  SimSprite *s;
  int tx, ty, vt, tile, attr;

  if (!sim) return;
  vt = EdW / 2;
  if (vt < 1) vt = 1;
  for (s = sim->sprite; s != NULL; s = s->next) {
    if (s->frame == 0) continue;
    if (s->type == TRA) {		/* train pivots on (x+48,y), w_sprite.c */
      tx = (s->x + 48) >> 4;
      ty = s->y >> 4;
    } else {
      tx = (s->x + s->x_hot) >> 4;
      ty = (s->y + s->y_hot) >> 4;
    }
    if (tx < ViewPanX || tx >= ViewPanX + vt ||
	ty < ViewPanY || ty >= ViewPanY + EdH)
      continue;
    tile = sprite_tile(s->type, &attr);
    vt_tile(EdTop + (ty - ViewPanY), EdLeft + (tx - ViewPanX) * 2, tile, attr);
  }
}

/* Engine callback: an editor view needs redrawing.  The whole frame is
 * rebuilt from the main loop every tick, so this just flags the view. */
void
DoUpdateEditor(SimView *view)
{
  if (view) view->invalid = 1;
}
