/* vt_input.c  --  tool selection, placement, and the query panel.
 *
 * The engine's tool logic (w_tool.c / w_con.c) is reused unchanged: the clean
 * entry point is DoTool(view, tool_state, tileX, tileY), which takes TILE
 * coordinates and returns 1 ok / 0 silent / -1 must-bulldoze / -2 no-funds.
 */

#include "sim.h"
#include "vt.h"
#include "vt_tiles.h"		/* VT_UI_* icon ids */

extern int DoTool(SimView *view, short tool, short x, short y);
extern int setWandState(SimView *view, short state);

/* Toolbar: a 3-column grid of tool buttons in grouped rows.  Each button is
 * its hotkey letter plus a tile from the game art (the zone-marker tiles are
 * literally big R/C/I glyphs; airport and seaport use the plane and ship
 * sprites; -1 = no tile, the code string is shown instead).  Order matches
 * the grid reading order; the grid_cols[] table gives how many tools are on
 * each row. */
typedef struct {
  short state;
  char key;
  char *code;
  short tile;
} ToolBtn;

#define SPRITE_TILE(n) (960 + (n))	/* VT_NTILE + index, see vt_tiles.h */

static ToolBtn toolbar[] = {
  /* row 0: zones            */ { residentialState, 'R', "R",  VT_UI_VILLA },
                                { commercialState,  'C', "C",  VT_UI_SHOP },
                                { industrialState,  'I', "I",  VT_UI_FACTORY },
  /* row 1: services + query */ { fireState,        'F', "F",  765 },
                                { queryState,       'Q', "??", -1  },
                                { policeState,      'P', "P",  774 },
  /* row 2: utilities        */ { wireState,        'W', "W",  218 },
                                { dozeState,        'B', "B",  44  },
                                { parkState,        'K', "\"", 840 },
  /* row 3: transport        */ { rrState,          'L', "RR", 226 },
                                { roadState,        'O', "RO", 66  },
  /* row 4: big buildings    */ { stadiumState,     'S', "ST", 784 },
                                { seaportState,     'E', "PO", SPRITE_TILE(3) },
  /* row 5: power plants     */ { powerState,       'G', "CP", 750 },
                                { nuclearState,     'N', "NP", 52  },
  /* row 6: airport          */ { airportState,     'A', "AP", SPRITE_TILE(2) }
};
#define NTOOLS ((int)(sizeof(toolbar) / sizeof(toolbar[0])))

static int grid_cols[] = { 3, 3, 3, 2, 2, 2, 1 };	/* tools per grid row */
#define NGRIDROWS ((int)(sizeof(grid_cols) / sizeof(grid_cols[0])))

/* toolbar accessors for the renderer */
int   vt_toolbar_count(void)    { return NTOOLS; }
int   vt_toolbar_state(int i)   { return toolbar[i].state; }
char  vt_toolbar_key(int i)     { return toolbar[i].key; }
char *vt_toolbar_code(int i)    { return toolbar[i].code; }
int   vt_toolbar_tile(int i)    { return toolbar[i].tile; }
int   vt_toolbar_gridrows(void) { return NGRIDROWS; }
int   vt_toolbar_rowlen(int r)  { return grid_cols[r]; }

/* Map a pressed key to a tool state, or -1.  Tool hotkeys are UPPERCASE (the
 * toolbar shows them that way), so lowercase keys stay free for movement
 * (hjkl) and quit (q). */
int
vt_tool_from_key(int ch)
{
  int i;
  if (ch < 'A' || ch > 'Z') return -1;
  for (i = 0; i < NTOOLS; i++)
    if (toolbar[i].key == ch) return toolbar[i].state;
  return -1;
}

static char *tool_names[] = {
  "Residential", "Commercial", "Industrial", "FireDept", "Query",
  "PoliceDept", "Wire", "Bulldozer", "Rail", "Road", "Chalk",
  "Eraser", "Stadium", "Park", "Seaport", "CoalPower", "Nuclear",
  "Airport", "Network"
};

char *
vt_tool_name(int state)
{
  if (state < 0 || state > networkState) return "?";
  return tool_names[state];
}

/* Per-tool build cost (mirrors CostOf[] in w_tool.c, for the status display). */
int
vt_tool_cost(int state)
{
  extern QUAD CostOf[];
  if (state < 0 || state > networkState) return 0;
  return (int)CostOf[state];
}

static int
cycle_index(int state)
{
  int i;
  for (i = 0; i < NTOOLS; i++)
    if (toolbar[i].state == state) return i;
  return 0;
}

void
vt_tool_next(SimView *view)
{
  setWandState(view, toolbar[(cycle_index(view->tool_state) + 1) % NTOOLS].state);
}

void
vt_tool_prev(SimView *view)
{
  setWandState(view,
	       toolbar[(cycle_index(view->tool_state) + NTOOLS - 1) % NTOOLS].state);
}

void
vt_tool_select(SimView *view, int state)
{
  setWandState(view, state);
}

/* ---- apply the current tool at the cursor -------------------------------- */

void
vt_apply_tool(SimView *view)
{
  int r = DoTool(view, view->tool_state, (short)CursorX, (short)CursorY);
  Kick();
  if (r == -1)
    vt_set_status("Area must be bulldozed first.");
  else if (r == -2)
    vt_set_status("Insufficient funds to build that.");
}

/* ---- query panel --------------------------------------------------------- */

int QueryActive = 0;
static char QStr[6][256];

/* engine callback (from DoShowZoneStatus in w_tool.c) */
void
vt_show_zone_status(char *zone, char *s0, char *s1, char *s2, char *s3,
		    char *s4, int x, int y)
{
  strncpy(QStr[0], zone ? zone : "", 255); QStr[0][255] = 0;
  strncpy(QStr[1], s0 ? s0 : "", 255); QStr[1][255] = 0;
  strncpy(QStr[2], s1 ? s1 : "", 255); QStr[2][255] = 0;
  strncpy(QStr[3], s2 ? s2 : "", 255); QStr[3][255] = 0;
  strncpy(QStr[4], s3 ? s3 : "", 255); QStr[4][255] = 0;
  strncpy(QStr[5], s4 ? s4 : "", 255); QStr[5][255] = 0;
  QueryActive = 1;
}

/* engine callback (from DidTool in w_tool.c): tool-success feedback */
void
vt_did_tool(char *name, int x, int y)
{
}

void
vt_query_dismiss(void)
{
  QueryActive = 0;
}

static char *QLabel[6] = {
  "Zone:     ", "Density:  ", "Value:    ",
  "Crime:    ", "Pollution:", "Growth:   "
};

void
vt_draw_query(void)
{
  int w = 40, h = 9, top, left, i;
  char line[300];

  if (!QueryActive) return;
  top = (ScrH - h) / 2;
  left = (ScrW - w) / 2;
  if (top < 0) top = 0;
  if (left < 0) left = 0;

  vt_frame(top, left, w, h, 0);
  vt_putn(top, left + 2, " Zone Query ", w - 4, VA_REV);
  for (i = 0; i < 6; i++) {
    sprintf(line, "%s %.24s", QLabel[i], QStr[i]);
    vt_putn(top + 1 + i, left + 2, line, w - 4, 0);
  }
  vt_putn(top + h - 1, left + 2, " any key to close ", w - 4, 0);
}
