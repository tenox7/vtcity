/* vt_menu.c  --  top menu bar with dropdown menus.
 *
 * A classic menu bar (row 0): File / Options / Disasters / Speed / Views.
 * Open with F10 or Esc; Left/Right switch menus, Up/Down move, Enter selects,
 * Esc closes.  Actions call the engine directly (toggles, speed, disasters,
 * new/quit) or open a dialog (budget/eval/graph).  The bar is drawn every
 * frame by the main loop; while a menu is open, keys are routed here.
 */

#include "sim.h"
#include "vt.h"

/* engine entry points */
extern int  setSpeed(short);
extern void MakeFire(void);
extern void MakeFlood(void);
extern void MakeEarthquake(void);
extern void MakeMeltdown(void);
extern void MakeMonster(void);
extern void MakeTornado(void);
extern void DoBudgetFromMenu(void);

/* action ids */
enum {
  A_NONE = 0, A_SEP,
  A_NEW, A_LOAD, A_LOAD_RES, A_SAVE, A_SAVEAS, A_QUIT,
  A_T_BUDGET, A_T_BULLDOZE, A_T_GOTO, A_T_DISAST, A_T_SOUND,
  A_T_ANIM, A_T_MSG, A_T_NOTICE,
  A_DIS_MONSTER, A_DIS_FIRE, A_DIS_FLOOD, A_DIS_TORNADO, A_DIS_QUAKE, A_DIS_MELT,
  A_SPD_PAUSE, A_SPD_SLOW, A_SPD_MED, A_SPD_FAST,
  A_BUDGET, A_EVAL, A_GRAPH, A_MAP
};

typedef struct { char *label; int id; } Item;
typedef struct { char *title; Item *items; int n; } Menu;

static Item file_items[] = {
  { "New City",          A_NEW },
  { "Load Built-in...",  A_LOAD_RES },
  { "Load from Disk...", A_LOAD },
  { "Save City",         A_SAVE },
  { "Save As...",        A_SAVEAS },
  { "",                  A_SEP },
  { "Quit",              A_QUIT }
};
static Item opt_items[] = {
  { "Auto Budget",   A_T_BUDGET },
  { "Auto Bulldoze", A_T_BULLDOZE },
  { "Auto Goto",     A_T_GOTO },
  { "Disasters",     A_T_DISAST },
  { "Sound",         A_T_SOUND },
  { "Animation",     A_T_ANIM },
  { "Messages",      A_T_MSG },
  { "Notices",       A_T_NOTICE }
};
static Item dis_items[] = {
  { "Monster",    A_DIS_MONSTER },
  { "Fire",       A_DIS_FIRE },
  { "Flood",      A_DIS_FLOOD },
  { "Tornado",    A_DIS_TORNADO },
  { "Earthquake", A_DIS_QUAKE },
  { "Meltdown",   A_DIS_MELT }
};
static Item spd_items[] = {
  { "Pause",  A_SPD_PAUSE },
  { "Slow",   A_SPD_SLOW },
  { "Medium", A_SPD_MED },
  { "Fast",   A_SPD_FAST }
};
static Item view_items[] = {
  { "Budget",     A_BUDGET },
  { "Evaluation", A_EVAL },
  { "Graph",      A_GRAPH },
  { "Map/Overlay",A_MAP }
};

static Menu menus[] = {
  { "File",      file_items, 7 },
  { "Options",   opt_items,  8 },
  { "Disasters", dis_items,  6 },
  { "Speed",     spd_items,  4 },
  { "Views",     view_items, 4 }
};
#define NMENUS ((int)(sizeof(menus) / sizeof(menus[0])))

static int MenuOpen = -1;	/* -1 = closed, else menu index */
static int MenuSel = 0;		/* highlighted item in the open menu */

int
vt_menu_active(void)
{
  return MenuOpen >= 0;
}

void
vt_menu_enter(void)
{
  MenuOpen = 0;
  MenuSel = 0;
}

/* current on/off state of a toggle action (for the checkbox) */
static int
toggle_state(int id)
{
  switch (id) {
  case A_T_BUDGET:   return autoBudget;
  case A_T_BULLDOZE: return autoBulldoze;
  case A_T_GOTO:     return autoGo;
  case A_T_DISAST:   return !NoDisasters;
  case A_T_SOUND:    return UserSoundOn;
  case A_T_ANIM:     return DoAnimation;
  case A_T_MSG:      return DoMessages;
  case A_T_NOTICE:   return DoNotices;
  }
  return -1;			/* not a toggle */
}

static void
do_action(int id)
{
  switch (id) {
  case A_NEW:      vt_newgame_modal(); break;
  case A_LOAD_RES: vt_load_embedded_modal(); break;
  case A_LOAD:     vt_load_modal(); break;
  case A_SAVE:   vt_save_modal(0); break;
  case A_SAVEAS: vt_save_modal(1); break;
  case A_QUIT:   Quitting = 1; break;

  case A_T_BUDGET:   autoBudget = !autoBudget; MustUpdateOptions = 1; break;
  case A_T_BULLDOZE: autoBulldoze = !autoBulldoze; MustUpdateOptions = 1; break;
  case A_T_GOTO:     autoGo = !autoGo; MustUpdateOptions = 1; break;
  case A_T_DISAST:   NoDisasters = !NoDisasters; MustUpdateOptions = 1; break;
  case A_T_SOUND:    UserSoundOn = !UserSoundOn; MustUpdateOptions = 1; break;
  case A_T_ANIM:     DoAnimation = !DoAnimation; MustUpdateOptions = 1; break;
  case A_T_MSG:      DoMessages = !DoMessages; MustUpdateOptions = 1; break;
  case A_T_NOTICE:   DoNotices = !DoNotices; MustUpdateOptions = 1; break;

  case A_DIS_MONSTER: MakeMonster(); vt_set_status("A monster attacks!"); break;
  case A_DIS_FIRE:    MakeFire(); vt_set_status("Fire reported!"); break;
  case A_DIS_FLOOD:   MakeFlood(); vt_set_status("Flooding reported!"); break;
  case A_DIS_TORNADO: MakeTornado(); vt_set_status("Tornado sighted!"); break;
  case A_DIS_QUAKE:   MakeEarthquake(); vt_set_status("Earthquake!"); break;
  case A_DIS_MELT:    MakeMeltdown(); vt_set_status("Nuclear meltdown!"); break;

  case A_SPD_PAUSE: setSpeed(0); break;
  case A_SPD_SLOW:  setSpeed(1); break;
  case A_SPD_MED:   setSpeed(2); break;
  case A_SPD_FAST:  setSpeed(3); break;

  case A_BUDGET: DoBudgetFromMenu(); break;
  case A_EVAL:   vt_eval_modal(); break;
  case A_GRAPH:  vt_graph_modal(); break;
  case A_MAP:    vt_minimap_cycle(); break;
  }
}

/* Dropdown geometry: mx = first item column (the frame border sits at mx-1),
 * w = item width.  Shifted left as needed so the whole box stays on screen. */
static void
menu_geom(int mi, int *mx, int *w)
{
  int i, l;

  *mx = 1;
  for (i = 0; i < mi; i++) *mx += (int)strlen(menus[i].title) + 3;
  *w = 12;
  for (i = 0; i < menus[mi].n; i++) {
    l = (int)strlen(menus[mi].items[i].label) + 5;	/* " [x] " + label */
    if (l > *w) *w = l;
  }
  while (*mx + *w + 1 > ScrW && *mx - 2 >= 1) *mx -= 2;
}

static int
next_item(int m, int sel, int dir)
{
  int n = menus[m].n, i = sel, guard = 0;
  do {
    i = (i + dir + n) % n;
    if (menus[m].items[i].id != A_SEP) return i;
  } while (++guard < n);
  return sel;
}

/* handle a key while a menu is open; returns 1 if consumed */
int
vt_menu_key(int ch)
{
  if (MenuOpen < 0) return 0;

  switch (ch) {
  case VK_LEFT: case 'h':
    MenuOpen = (MenuOpen - 1 + NMENUS) % NMENUS; MenuSel = 0; break;
  case VK_RIGHT: case 'l':
    MenuOpen = (MenuOpen + 1) % NMENUS; MenuSel = 0; break;
  case VK_UP: case 'k':
    MenuSel = next_item(MenuOpen, MenuSel, -1); break;
  case VK_DOWN: case 'j':
    MenuSel = next_item(MenuOpen, MenuSel, 1); break;
  case '\r': case '\n':
    { int id = menus[MenuOpen].items[MenuSel].id;
      MenuOpen = -1;
      vt_redraw();		/* clear the dropdown before a modal opens */
      if (id != A_SEP) do_action(id); }
    break;
  case VK_ESC: case VK_F10:
    MenuOpen = -1; break;
  default:
    return 1;			/* swallow other keys while menu open */
  }
  return 1;
}

void
vt_menu_draw(void)
{
  int i, x;

  /* menu bar: full-width reverse; the open title is additionally bold */
  vt_fill(0, 0, ScrW, 1, ' ', VT_CS_ASCII, VA_REV);
  x = 1;
  for (i = 0; i < NMENUS; i++) {
    int attr = (MenuOpen == i) ? (VA_REV | VA_BOLD) : VA_REV;
    vt_put(0, x, ' ', VT_CS_ASCII, attr);
    vt_puts(0, x + 1, menus[i].title, attr);
    vt_put(0, x + 1 + (int)strlen(menus[i].title), ' ', VT_CS_ASCII, attr);
    x += (int)strlen(menus[i].title) + 3;
  }

  /* open dropdown */
  if (MenuOpen >= 0) {
    Menu *m = &menus[MenuOpen];
    int w, mx, j;

    menu_geom(MenuOpen, &mx, &w);
    vt_frame(1, mx - 1, w + 2, m->n + 2, 0);
    for (j = 0; j < m->n; j++) {
      char line[80];
      Item *it = &m->items[j];
      int st, attr = (j == MenuSel) ? VA_REV : 0;

      if (it->id == A_SEP) {		/* rule joined into the frame sides */
	vt_put(2 + j, mx - 1, VG_LTEE, VT_CS_GFX, 0);
	vt_fill(2 + j, mx, w, 1, VG_HLINE, VT_CS_GFX, 0);
	vt_put(2 + j, mx + w, VG_RTEE, VT_CS_GFX, 0);
	continue;
      }
      st = toggle_state(it->id);
      if (st >= 0)			/* both forms fill the full width */
	sprintf(line, " [%c] %-*s", st ? 'x' : ' ', w - 5, it->label);
      else
	sprintf(line, " %-*s", w - 1, it->label);
      vt_putn(2 + j, mx, line, w, attr);
    }
  }
}
