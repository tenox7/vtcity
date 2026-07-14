/* vt_main.c  --  VT City: program entry, engine bring-up, main loop.
 *
 * Replaces sim.c's main/tk_main and the Tk timer-driven sim_loop.  The game
 * runs a single fixed-rate tick: every SIM_TICK_MS we call SimFrame() (which
 * self-gates on SimSpeed) and MoveObjects(); input is polled while waiting
 * for the next tick and rendering happens once per tick through the diffed
 * cell buffer in vt_term.c.
 */

#include "sim.h"
#include "vt.h"

/* ---- globals that used to live in the (discarded) sim.c driver ----------- */

char *MicropolisVersion = "4.0";
Sim *sim = NULL;
int sim_loops = 0;
int sim_delay = 50;
int sim_skips = 0;
int sim_skip = 0;
int sim_paused = 0;
int sim_paused_speed = 3;
int sim_tty = 0;
int heat_steps = 0;
int heat_flow = -7;
int heat_rule = 0;
int heat_wrap = 3;
struct timeval start_time, now_time, beat_time, last_now_time;
char *CityFileName = NULL;
int Startup = 0;
int StartupGameLevel = 0;
char *StartupName = NULL;
int WireMode = 0;
int MultiPlayerMode = 0;
int TilesAnimated = 0;
int DoAnimation = 1;
int DoMessages = 1;
int DoNotices = 1;
char *Displays = NULL;
char *FirstDisplay = NULL;
int ExitReturn = 0;

/* HomeDir / ResourceDir / HostName are defined (as globals) by w_resrc.c;
 * env_init() below fills them in from $SIMHOME. */

/* ---- shared front-end state (declared extern in vt.h) -------------------- */

SimView *EditorView = NULL;
int CursorX = WORLD_X / 2;
int CursorY = WORLD_Y / 2;
int ViewPanX = 0;
int ViewPanY = 0;
int Quitting = 0;

#define SIM_TICK_MS 50

sim_exit(int val)
{
  tkMustExit = 1;
  Quitting = 1;
  ExitReturn = val;
}

/* Does <dir> contain a "cities/" folder? (the bundled example cities) */
static int
dir_has_cities(char *dir)
{
  char p[600];
  struct stat st;
  sprintf(p, "%s/cities", dir);
  return (stat(p, &st) == 0) && S_ISDIR(st.st_mode);
}

static char HomeDirBuf[600];

/* Resolve HomeDir (replaces sim.c's env_init).  String and scenario resources
 * are baked into the binary (res_data.h), so nothing is loaded from a res/
 * directory at runtime.  HomeDir only seeds the Load-City browser's starting
 * folder ($HomeDir/cities). */
static void
env_init(void)
{
  char *s = getenv("SIMHOME");
  char *cands[4];
  int n = 0, i;

  HostName = "localhost";
  ResourceDir = NULL;			/* resources are embedded, not on disk */

  if (s && *s && dir_has_cities(s)) {
    strcpy(HomeDirBuf, s);
    HomeDir = HomeDirBuf; return;
  }

  cands[n++] = ".";			/* run from the repo / install root   */
  cands[n++] = "..";			/* run from src/ (the build dir)      */
  cands[n++] = "../..";
  cands[n++] = "/usr/local/share/vtcity";
  for (i = 0; i < n; i++) {
    if (dir_has_cities(cands[i])) {
      strcpy(HomeDirBuf, cands[i]);
      HomeDir = HomeDirBuf; return;
    }
  }

  strcpy(HomeDirBuf, (s && *s) ? s : ".");
  HomeDir = HomeDirBuf;
}

/* ---- engine bring-up (subset of sim.c's sim_init) ------------------------ */

static void
engine_init(void)
{
  gettimeofday(&start_time, NULL);
  gettimeofday(&beat_time, NULL);
  gettimeofday(&now_time, NULL);
  last_now_time = now_time;

  UserSoundOn = 0;
  MustUpdateOptions = 1;
  HaveLastMessage = 0;
  ScenarioID = 0;
  StartingYear = 1900;
  tileSynch = 0x01;
  sim_skips = sim_skip = 0;
  autoGo = 1;
  CityTax = 7;
  CityTime = 50;
  NoDisasters = 0;
  PunishCnt = 0;
  autoBulldoze = 1;
  autoBudget = 1;
  MesNum = 0;
  LastMesTime = 0;
  flagBlink = 1;
  SimSpeed = 3;
  ChangeEval();
  MessagePort = 0;
  MesX = MesY = 0;
  sim_paused = 0;
  sim_loops = 0;
  InitSimLoad = 2;
  tkMustExit = 0;
  ExitReturn = 0;

  InitializeSound();
  initMapArrays();
  initGraphs();
  InitFundingLevel();
  setUpMapProcs();
  StopEarthquake();

  sim = MakeNewSim();
  EditorView = MakeNewView();
  EditorView->type = Editor_Class;
  EditorView->tool_state = residentialState;
  EditorView->tool_state_save = -1;
  EditorView->map_state = ALMAP;
  EditorView->super_user = 1;
  sim->editor = EditorView;
  sim->editors = 1;

  ResetMapState();
  ResetEditorState();
  ClearMap();
  InitWillStuff();
  SetFunds(5000);
  SetGameLevelFunds(StartupGameLevel);
  setSpeed(0);
  setSkips(0);
}

static void
start_new_city(int seed)
{
  GenerateSomeCity(seed);
  setCityName("Micropolis");
  SetGameLevelFunds(StartupGameLevel);
  setSpeed(1);
}

/* called from the File menu */
void
start_new_city_menu(void)
{
  start_new_city((int)Rand16());
  EditorView->tool_state = residentialState;
  CursorX = WORLD_X / 2;
  CursorY = WORLD_Y / 2;
}

static int
start_load_city(char *fname)
{
  if (!LoadCity(fname)) return 0;
  DoSimInit();
  Kick();
  setSpeed(1);
  return 1;
}

/* ---- input --------------------------------------------------------------- */

static void
handle_key(int ch)
{
  int tool;

  if (ch == '`') {			/* screenshot always allowed */
    vt_shot("/tmp/vtcity_shot.txt");
    vt_set_status("screenshot -> /tmp/vtcity_shot.txt");
    return;
  }

  /* menu bar takes priority while open; open it on Esc / F10 / Do */
  if (vt_menu_active()) {
    vt_menu_key(ch);
    return;
  }
  if (ch == VK_ESC || ch == VK_F10) {
    vt_menu_enter();
    return;
  }

  /* a popup swallows the next keypress to dismiss itself */
  if (NoticeActive) {
    vt_notice_dismiss();
    return;
  }
  if (QueryActive) {
    vt_query_dismiss();
    return;
  }

  /* single-letter tool hotkeys (the toolbar buttons) */
  tool = vt_tool_from_key(ch);
  if (tool >= 0) {
    vt_tool_select(EditorView, tool);
    return;
  }

  switch (ch) {
  case 'q': case 3:			/* ^C arrives as a raw byte (ISIG off) */
    Quitting = 1;
    break;
  case VK_UP: case 'k':
    if (CursorY > 0) CursorY--;
    break;
  case VK_DOWN: case 'j':
    if (CursorY < WORLD_Y - 1) CursorY++;
    break;
  case VK_LEFT: case 'h':
    if (CursorX > 0) CursorX--;
    break;
  case VK_RIGHT: case 'l':
    if (CursorX < WORLD_X - 1) CursorX++;
    break;

  /* tool selection: uppercase letters (handled above) or cycle */
  case ']': case '\t':
    vt_tool_next(EditorView);
    break;
  case '[':
    vt_tool_prev(EditorView);
    break;

  /* apply the current tool at the cursor */
  case '\n': case '\r': case 'x':
    vt_clear_status();
    vt_apply_tool(EditorView);
    break;

  /* speed / pause */
  case ' ':
    if (SimSpeed) setSpeed(0); else setSpeed(3);
    break;
  case '0': setSpeed(0); break;
  case '1': setSpeed(1); break;
  case '2': setSpeed(2); break;
  case '3': setSpeed(3); break;

  case 'm':				/* cycle the overview minimap + overlays */
    vt_minimap_cycle();
    break;

  case 'g': case 'G':
    start_new_city(Rand16());
    break;
  }
}

/* ---- pacing -------------------------------------------------------------- */

static long
ms_since(struct timeval *t0)
{
  struct timeval now;
  gettimeofday(&now, NULL);
  return (now.tv_sec - t0->tv_sec) * 1000L +
	 (now.tv_usec - t0->tv_usec) / 1000L;
}

/* Redraw the whole frame into the cell buffer.  Also called by vt_menu.c
 * before it launches a modal, so the dropdown is not left under the dialog. */
void
vt_redraw(void)
{
  vt_draw_toolbar(EditorView);
  vt_draw_minimap();		/* sets MinimapW before the editor sizes itself */
  vt_draw_editor(EditorView);
  vt_draw_status(EditorView);
  vt_draw_minimap_late();	/* narrow-terminal overlay, over the editor */
  vt_menu_draw();		/* bar + dropdown on top of the editor */
  vt_draw_query();
  vt_draw_notice();
}

int
main(int argc, char *argv[])
{
  struct timeval last_tick;
  char *loadfile = NULL;
  char *shot_path = NULL;
  int shot_frames = 60;
  int seed = 0, i, have_seed = 0;
  int fontsel = 0, gwidth = 0, noquery = 0;

  for (i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "-shot") && i + 1 < argc) {
      shot_path = argv[++i];			/* headless render test */
      VtHeadless = 1;
    } else if (!strcmp(argv[i], "-frames") && i + 1 < argc) {
      shot_frames = atoi(argv[++i]);
    } else if (!strcmp(argv[i], "-t") && i + 1 < argc) {
      fontsel = atoi(argv[++i]);		/* force model: 320|340|420 */
    } else if (!strcmp(argv[i], "-w") && i + 1 < argc) {
      gwidth = atoi(argv[++i]);			/* glyph width, e.g. 8 or 9 */
    } else if (!strcmp(argv[i], "-noquery")) {
      noquery = 1;				/* skip DA probes */
    } else if (argv[i][0] == '-') {
      fprintf(stderr,
	"usage: vtcity [-t 320|340|420] [-w 5..15] [-noquery] [city.cty | seed]\n");
      return 1;
    } else if (!loadfile && (strstr(argv[i], ".cty") || strstr(argv[i], ".scn"))) {
      loadfile = argv[i];
    } else {
      seed = atoi(argv[i]);
      have_seed = 1;
    }
  }

  env_init();
  engine_init();

  if (loadfile) {
    if (!start_load_city(loadfile)) {
      fprintf(stderr, "Could not load city file '%s'\n", loadfile);
      return 1;
    }
  } else {
    start_new_city(have_seed ? seed : (int)Rand16());
  }

  CursorX = WORLD_X / 2;
  CursorY = WORLD_Y / 2;
  EditorView->tool_state = residentialState;	/* ResetEditorState defaults to doze */

  /* headless screenshot mode: advance a few frames, dump the cells, exit */
  if (shot_path) {
    for (i = 0; i < shot_frames; i++) {
      SimFrame();
      MoveObjects();
      if (DoAnimation) animateTiles();
    }
    DoUpdateHeads();
    scoreDoer();
    vt_redraw();
    vt_shot(shot_path);
    return 0;
  }

  vt_open(fontsel, gwidth, noquery);

  gettimeofday(&last_tick, NULL);

  while (!Quitting && !tkMustExit) {
    long left = SIM_TICK_MS - ms_since(&last_tick);
    int ch = vt_getkey(left > 0 ? (int)left : 0);
    /* drain the whole backlog: on a slow line output-bound frames must not
     * leave held-key autorepeat queued up (runaway pan after release) */
    while (ch != VK_NONE && !Quitting) {
      handle_key(ch);
      ch = vt_getkey(0);
    }

    if (ms_since(&last_tick) >= SIM_TICK_MS) {
      gettimeofday(&last_tick, NULL);
      gettimeofday(&now_time, NULL);
      flagBlink = (now_time.tv_usec < 500000) ? 1 : -1;
      if (SimSpeed) {
	SimFrame();
	MoveObjects();
	sim_loops++;
      }
      if (DoAnimation) animateTiles();
      if (ShakeNow > 0) ShakeNow--;	/* earthquake shake decays */
      DoUpdateHeads();		/* funds/date/demand + message ticker + notices */
      scoreDoer();		/* refresh CityScore/Class if EvalChanged */

      vt_redraw();
      vt_present();
    }
  }

  vt_close();
  return ExitReturn;
}
