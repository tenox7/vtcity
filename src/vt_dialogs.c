/* vt_dialogs.c  --  modal dialogs (budget, evaluation, graphs, load/save,
 * new game, text prompt).
 *
 * A modal dialog runs its own nested key loop, so the simulation is frozen
 * while it is open (the main loop -- and thus SimFrame -- is suspended).  It
 * reads/writes the engine's budget globals directly.  A dialog draws only its
 * own window into the cell buffer; the pre-dialog frame stays underneath and
 * the main loop rebuilds the whole screen on the next tick.
 */

#include "sim.h"
#include <dirent.h>
#include "vt.h"

/* engine budget globals (defined in w_budget.c) */
extern float roadPercent, policePercent, firePercent;
extern QUAD roadValue, policeValue, fireValue;
extern QUAD roadMaxValue, policeMaxValue, fireMaxValue;
extern int makeDollarDecimalStr(char *numStr, char *dollarStr);

static void
dollar(long v, char *out)
{
  char num[64];
  sprintf(num, "%ld", v);
  makeDollarDecimalStr(num, out);
}

/* pad a line with spaces to `w` so a reverse-video bar covers the full row */
static void
pad_to(char *s, int w)
{
  int n = (int)strlen(s);
  while (n < w) s[n++] = ' ';
  s[n] = 0;
}

/* one funding row: label, meter, percent, got (funded) / want (100%) */
static void
fund_row(int row, int col, int w, char *label, long want, float pct, int sel)
{
  char got[64], wnt[64], buf[160], bar[12];
  int i, n = (int)(pct * 10 + 0.5);	/* 0..10 bar */

  dollar((long)(want * pct), got);
  dollar(want, wnt);
  for (i = 0; i < 10; i++) bar[i] = (i < n) ? '=' : ' ';
  bar[10] = 0;
  sprintf(buf, " %-7s [%s] %3d%%  %10s / %-10s",
	  label, bar, (int)(pct * 100 + 0.5), got, wnt);
  if ((int)strlen(buf) > w) buf[w] = 0;
  pad_to(buf, w);
  vt_putn(row, col, buf, w, sel ? VA_REV : 0);
}

/*
 * Modal budget dialog.  Called from w_budget.c (ShowBudgetWindowAndStartWaiting).
 * sel: 0=tax 1=road 2=fire 3=police.  Arrows/hjkl move; left/right or -/+ adjust;
 * Enter/Esc close.  Adjusting a percent updates *Value so the caller spends it.
 */
void
vt_budget_modal(void)
{
  int sel = 0, done = 0, top, left, w = 56, h = 13, ch;
  char buf[120], d1[64], d2[64];

  if (VtHeadless) return;	/* -shot: the engine may force this open when
				 * the city runs dry; accept the defaults */

  while (!done) {
    long cashflow, spend;

    /* keep funded amounts in sync with the sliders */
    roadValue = (QUAD)(roadMaxValue * roadPercent);
    fireValue = (QUAD)(fireMaxValue * firePercent);
    policeValue = (QUAD)(policeMaxValue * policePercent);
    spend = (long)roadValue + (long)fireValue + (long)policeValue;
    cashflow = (long)TaxFund - spend;

    top = (ScrH - h) / 2; if (top < 0) top = 0;
    left = (ScrW - w) / 2; if (left < 0) left = 0;

    vt_frame(top, left, w, h, 0);
    vt_putn(top, left + 2, " CITY BUDGET ", w - 4, VA_REV);

    sprintf(buf, " Tax rate: %2d%%", CityTax);
    pad_to(buf, w - 4);
    vt_putn(top + 2, left + 2, buf, w - 4, sel == 0 ? VA_REV : 0);

    dollar((long)TaxFund, d1);
    sprintf(buf, " Taxes collected: %s", d1);
    vt_putn(top + 3, left + 2, buf, w - 4, 0);

    fund_row(top + 5, left + 2, w - 4, "Road",   (long)roadMaxValue,   roadPercent,   sel == 1);
    fund_row(top + 6, left + 2, w - 4, "Fire",   (long)fireMaxValue,   firePercent,   sel == 2);
    fund_row(top + 7, left + 2, w - 4, "Police", (long)policeMaxValue, policePercent, sel == 3);

    dollar(cashflow < 0 ? -cashflow : cashflow, d1);
    dollar((long)TotalFunds + cashflow, d2);
    sprintf(buf, " Cash flow: %c%s    Funds after: %s",
	    cashflow < 0 ? '-' : '+', d1, d2);
    vt_putn(top + 9, left + 2, buf, w - 4, 0);

    vt_putn(top + h - 1, left + 2,
	    " up/down select  left/right adjust  enter=ok ", w - 4, VA_BOLD);
    vt_present();

    ch = vt_getkey(100);
    switch (ch) {
    case VK_NONE: break;
    case VK_UP: case 'k':   sel = (sel + 3) % 4; break;
    case VK_DOWN: case 'j': sel = (sel + 1) % 4; break;
    case VK_LEFT: case 'h': case '-':
      if (sel == 0) { if (CityTax > 0) CityTax--; }
      else if (sel == 1) { roadPercent -= 0.05f; if (roadPercent < 0) roadPercent = 0; }
      else if (sel == 2) { firePercent -= 0.05f; if (firePercent < 0) firePercent = 0; }
      else { policePercent -= 0.05f; if (policePercent < 0) policePercent = 0; }
      break;
    case VK_RIGHT: case 'l': case '+': case '=':
      if (sel == 0) { if (CityTax < 20) CityTax++; }
      else if (sel == 1) { roadPercent += 0.05f; if (roadPercent > 1) roadPercent = 1; }
      else if (sel == 2) { firePercent += 0.05f; if (firePercent > 1) firePercent = 1; }
      else { policePercent += 0.05f; if (policePercent > 1) policePercent = 1; }
      break;
    case '\n': case '\r': case VK_ESC: case 'q':
      done = 1; break;
    }
  }

  roadValue = (QUAD)(roadMaxValue * roadPercent);
  fireValue = (QUAD)(fireMaxValue * firePercent);
  policeValue = (QUAD)(policeMaxValue * policePercent);
}

/* ---- evaluation window --------------------------------------------------- */

extern char *probStr[10], *cityClassStr[6], *cityLevelStr[3];
extern int CurrentYear(void);

void
vt_eval_modal(void)
{
  int top, left, w = 52, h = 16, i, done = 0;
  char buf[120], d[64];

  while (!done) {
    top = (ScrH - h) / 2; if (top < 0) top = 0;
    left = (ScrW - w) / 2; if (left < 0) left = 0;

    vt_frame(top, left, w, h, 0);
    sprintf(buf, " CITY EVALUATION  %d ", CurrentYear());
    vt_putn(top, left + 2, buf, w - 4, VA_REV);

    sprintf(buf, " Public Opinion:   Positive %d%%   Negative %d%%",
	    (int)CityYes, (int)CityNo);
    vt_putn(top + 2, left + 2, buf, w - 4, 0);

    vt_putn(top + 4, left + 2, " Worst Problems:", w - 4, 0);
    for (i = 0; i < 4; i++) {
      int p = ProblemOrder[i], v = (p >= 0 && p < 10) ? ProblemVotes[p] : 0;
      if (v > 0)
	sprintf(buf, "   %d. %-14s %d%%", i + 1, probStr[p], v);
      else
	sprintf(buf, "   %d. --", i + 1);
      vt_putn(top + 5 + i, left + 2, buf, w - 4, 0);
    }

    vt_putn(top + 10, left + 2, " Statistics:", w - 4, 0);
    sprintf(d, "%ld", (long)CityPop);
    sprintf(buf, "   Population:   %s  (%+d)", d, (int)deltaCityPop);
    vt_putn(top + 11, left + 2, buf, w - 4, 0);
    { char num[64]; sprintf(num, "%ld", (long)CityAssValue); makeDollarDecimalStr(num, d); }
    sprintf(buf, "   Assessed Value: %s", d);
    vt_putn(top + 12, left + 2, buf, w - 4, 0);
    sprintf(buf, "   City Class: %s     Level: %s",
	    cityClassStr[(CityClass >= 0 && CityClass < 6) ? CityClass : 0],
	    cityLevelStr[(GameLevel >= 0 && GameLevel < 3) ? GameLevel : 0]);
    vt_putn(top + 13, left + 2, buf, w - 4, 0);

    sprintf(buf, " Score: %d  (annual change %+d)  -- any key -- ",
	    (int)CityScore, (int)deltaCityScore);
    vt_putn(top + h - 1, left + 2, buf, w - 4, VA_BOLD);
    vt_present();

    if (vt_getkey(100) != VK_NONE) done = 1;
  }
}

/* ---- history graphs ------------------------------------------------------ */

extern short *ResHis, *ComHis, *IndHis, *MoneyHis, *CrimeHis, *PollutionHis;

/* one history row: scaled to its own max, drawn with a density ramp,
 * newest sample on the right */
static void
sparkline(int row, int col, int width, char *label, short *arr, int off)
{
  static char ramp[] = " .:-=+*#@";
  int i, hi = 1, v;

  for (i = 0; i < width; i++) { v = arr[off + i]; if (v > hi) hi = v; }
  vt_puts(row, col, label, VA_BOLD);
  for (i = 0; i < width; i++) {
    v = arr[off + (width - 1 - i)];
    if (v < 0) v = 0;
    vt_put(row, col + 6 + i, ramp[(v * 8) / hi], VT_CS_ASCII, 0);
  }
}

void
vt_graph_modal(void)
{
  int top, left, w, h = 12, done = 0, range = 0, width, off, ch;
  char buf[120];

  while (!done) {
    w = ScrW - 6; if (w > 90) w = 90; if (w < 30) w = 30;
    top = (ScrH - h) / 2; if (top < 0) top = 0;
    left = (ScrW - w) / 2; if (left < 0) left = 0;
    width = w - 9; if (width > 120) width = 120;	/* keep off the frame */
    off = range ? 120 : 0;

    vt_frame(top, left, w, h, 0);
    sprintf(buf, " CITY HISTORY  (%s)   r=toggle range ",
	    range ? "120 years" : "10 years");
    vt_putn(top, left + 2, buf, w - 4, VA_REV);

    sparkline(top + 3, left + 2, width, "Res  ", ResHis,       off);
    sparkline(top + 4, left + 2, width, "Com  ", ComHis,       off);
    sparkline(top + 5, left + 2, width, "Ind  ", IndHis,       off);
    sparkline(top + 6, left + 2, width, "Cash ", MoneyHis,     off);
    sparkline(top + 7, left + 2, width, "Crime", CrimeHis,     off);
    sparkline(top + 8, left + 2, width, "Poll ", PollutionHis, off);
    vt_putn(top + 10, left + 2, " oldest <-------------------- newest ", w - 4, 0);
    vt_putn(top + h - 1, left + 2, " any other key to close ", w - 4, VA_BOLD);
    vt_present();

    ch = vt_getkey(100);
    switch (ch) {
    case VK_NONE: break;
    case 'r': case 'R': range = !range; break;
    default: done = 1; break;
    }
  }
}

/* ---- text-input prompt (filenames) --------------------------------------- */

/* Small one-line entry box.  Printable characters append, backspace erases,
 * Enter accepts (returns 1), Esc cancels (returns 0).  buf holds the initial
 * text and receives the result. */
int
vt_prompt(char *title, char *buf, int buflen)
{
  int top, left, w = 56, h = 5, done = 0, ok = 0, pos, ch, len;
  char *p;

  pos = (int)strlen(buf);
  while (!done) {
    top = ScrH / 2 - 2; if (top < 0) top = 0;
    left = (ScrW - w) / 2; if (left < 0) left = 0;

    vt_frame(top, left, w, h, 0);
    vt_putn(top, left + 2, title, w - 4, VA_REV);
    vt_fill(top + 2, left + 2, w - 4, 1, ' ', VT_CS_ASCII, VA_UNDER);
    len = (int)strlen(buf);			/* show the tail when long */
    p = buf + (len > w - 5 ? len - (w - 5) : 0);
    vt_putn(top + 2, left + 2, p, w - 4, VA_UNDER);
    vt_putn(top + h - 1, left + 2, " enter=ok  esc=cancel ", w - 4, VA_BOLD);
    vt_present();

    ch = vt_getkey(100);
    if (ch == VK_NONE) continue;
    if (ch == '\n' || ch == '\r') { ok = 1; done = 1; }
    else if (ch == VK_ESC) { done = 1; }
    else if (ch == 127 || ch == 8) {
      if (pos > 0) buf[--pos] = 0;
    } else if (ch >= 32 && ch < 127 && pos < buflen - 1) {
      buf[pos++] = (char)ch; buf[pos] = 0;
    }
  }
  return ok;
}

/* ---- load / save --------------------------------------------------------- */

extern int LoadCity(char *filename);
extern int SaveCityAs(char *filename);
extern int SaveCity(void);
extern char *CityFileName;

extern char *HomeDir;

#define FB_MAX 512

typedef struct { char name[256]; int isdir; } FBEnt;

static int
fb_cmp(const void *a, const void *b)
{
  const FBEnt *x = (const FBEnt *)a, *y = (const FBEnt *)b;
  if (x->isdir != y->isdir) return y->isdir - x->isdir;	/* directories first */
  return strcmp(x->name, y->name);
}

static int
fb_is_city(char *name)
{
  int n = (int)strlen(name);
  return (n > 4) && (!strcmp(name + n - 4, ".cty") || !strcmp(name + n - 4, ".scn"));
}

/* read <dir> into ents[] (".." first, then dirs, then .cty/.scn); returns count */
static int
fb_read(char *dir, FBEnt *ents, int max)
{
  DIR *d;
  struct dirent *e;
  struct stat st;
  char path[1200];
  int n = 0;

  strcpy(ents[n].name, ".."); ents[n].isdir = 1; n++;
  d = opendir(dir);
  if (d) {
    while ((e = readdir(d)) != NULL && n < max) {
      if (e->d_name[0] == '.') continue;		/* skip dotfiles + . .. */
      sprintf(path, "%s/%s", dir, e->d_name);
      if (stat(path, &st) != 0) continue;
      if (S_ISDIR(st.st_mode)) {
	strncpy(ents[n].name, e->d_name, 255); ents[n].name[255] = 0;
	ents[n].isdir = 1; n++;
      } else if (fb_is_city(e->d_name)) {
	strncpy(ents[n].name, e->d_name, 255); ents[n].name[255] = 0;
	ents[n].isdir = 0; n++;
      }
    }
    closedir(d);
  }
  if (n > 1) qsort(ents + 1, n - 1, sizeof(FBEnt), fb_cmp);	/* keep ".." first */
  return n;
}

/*
 * File browser: navigate directories with the arrow keys, Enter opens a folder
 * (".." goes up) or loads a .cty/.scn file, Esc cancels.
 */
void
vt_load_modal(void)
{
  char cwd[1200], tmp[1300], line[320];
  FBEnt ents[FB_MAX];
  int n, sel = 0, off = 0, done = 0;
  int top, left, w, h, listh, i, ch, act;

  sprintf(tmp, "%s/cities", HomeDir ? HomeDir : ".");	/* start near the cities */
  if (!realpath(tmp, cwd))
    if (!getcwd(cwd, sizeof(cwd))) strcpy(cwd, ".");

  n = fb_read(cwd, ents, FB_MAX);

  while (!done) {
    w = ScrW - 8; if (w > 64) w = 64; if (w < 24) w = 24;
    /* fixed height (don't shrink to fit the entry count) so a smaller directory
     * fully overwrites a larger one -- no leftover rows below the box */
    h = ScrH - 4; if (h > 26) h = 26; if (h < 8) h = 8;
    listh = h - 4;
    top = (ScrH - h) / 2; if (top < 0) top = 0;
    left = (ScrW - w) / 2; if (left < 0) left = 0;

    if (sel < 0) sel = 0;
    if (sel >= n) sel = n - 1;
    if (sel < off) off = sel;
    if (sel >= off + listh) off = sel - listh + 1;

    vt_frame(top, left, w, h, 0);
    vt_putn(top, left + 2, " Load City ", w - 4, VA_REV);
    { int l = (int)strlen(cwd); char *p = cwd + (l > w - 4 ? l - (w - 4) : 0);
      vt_putn(top + 1, left + 2, p, w - 4, VA_BOLD); }

    for (i = 0; i < listh && off + i < n; i++) {
      FBEnt *en = &ents[off + i];
      int selrow = (off + i == sel);
      sprintf(line, " %.256s%s", en->name, en->isdir ? "/" : "");
      if ((int)strlen(line) > w - 2) line[w - 2] = 0;
      pad_to(line, w - 2);
      vt_putn(top + 2 + i, left + 1, line, w - 2,
	      selrow ? VA_REV : (en->isdir ? VA_BOLD : 0));
    }

    vt_putn(top + h - 1, left + 2, " up/down  enter=open  esc=cancel ", w - 4, VA_BOLD);
    vt_present();

    act = 0;
    ch = vt_getkey(100);
    switch (ch) {
    case VK_NONE: break;
    case VK_UP: case 'k':   sel--; break;
    case VK_DOWN: case 'j': sel++; break;
    case '\n': case '\r':
      act = 1; break;
    case VK_ESC: case 'q':
      done = 1; break;
    }
    if (act && n > 0) {
      if (ents[sel].isdir) {
	sprintf(tmp, "%s/%s", cwd, ents[sel].name);
	if (realpath(tmp, cwd)) { n = fb_read(cwd, ents, FB_MAX); sel = 0; off = 0; }
      } else {
	sprintf(tmp, "%s/%s", cwd, ents[sel].name);	/* mutable buffer for LoadCity */
	if (LoadCity(tmp)) {
	  CursorX = WORLD_X / 2; CursorY = WORLD_Y / 2;
	  vt_set_status("City loaded.");
	} else {
	  vt_set_status("Could not load that file.");
	}
	done = 1;
      }
    }
  }
}

void
vt_save_modal(int saveas)
{
  char path[256];

  if (!saveas && CityFileName && CityFileName[0]) {
    if (SaveCity()) vt_set_status("City saved.");
    else vt_set_status("Save failed.");
    return;
  }
  path[0] = 0;
  if (CityFileName && CityFileName[0]) {	/* loaded/saved from disk */
    strncpy(path, CityFileName, sizeof(path) - 1);
    path[sizeof(path) - 1] = 0;
  } else if (CityName && CityName[0]) {
    sprintf(path, "%.240s.cty", CityName);	/* built-in: suggest its name */
  } else {
    strcpy(path, "mycity.cty");
  }
  if (vt_prompt(" Save city as -- enter path: ", path, sizeof(path))) {
    if (SaveCityAs(path)) vt_set_status("City saved.");
    else vt_set_status("Save failed.");
  }
}

/* ---- new game / scenario picker ------------------------------------------ */

extern int LoadScenario(short s);
extern int GenerateSomeCity(int r);
extern int SetGameLevelFunds(short);
extern int setCityName(char *);
extern int setSpeed(short);
extern short Rand16(void);

static char *newgame_items[] = {
  "New City  -  Easy    ($20,000)",
  "New City  -  Medium  ($10,000)",
  "New City  -  Hard    ($5,000)",
  "Scenario: Dullsville      1900",
  "Scenario: San Francisco   1906",
  "Scenario: Hamburg         1944",
  "Scenario: Bern            1965",
  "Scenario: Tokyo           1957",
  "Scenario: Detroit         1972",
  "Scenario: Boston          2010",
  "Scenario: Rio de Janeiro  2047"
};
#define NG_N 11

void
vt_newgame_modal(void)
{
  int top, left, w = 40, h = NG_N + 5, sel = 0, done = 0, i, ch, act;
  char line[80];

  while (!done) {
    top = (ScrH - h) / 2; if (top < 0) top = 0;
    left = (ScrW - w) / 2; if (left < 0) left = 0;

    vt_frame(top, left, w, h, 0);
    vt_putn(top, left + 2, " NEW GAME ", w - 4, VA_REV);
    for (i = 0; i < NG_N; i++) {
      sprintf(line, " %s", newgame_items[i]);
      pad_to(line, w - 2);
      vt_putn(top + 2 + i, left + 1, line, w - 2, i == sel ? VA_REV : 0);
    }
    vt_putn(top + h - 1, left + 2, " enter=start  esc=cancel ", w - 4, VA_BOLD);
    vt_present();

    act = 0;
    ch = vt_getkey(100);
    switch (ch) {
    case VK_NONE: break;
    case VK_UP: case 'k':   sel = (sel + NG_N - 1) % NG_N; break;
    case VK_DOWN: case 'j': sel = (sel + 1) % NG_N; break;
    case '\n': case '\r':
      act = 1; break;
    case VK_ESC: case 'q':
      done = 1; break;
    }
    if (act) {
      if (sel < 3) {
	StartupGameLevel = sel;
	GenerateSomeCity((int)Rand16());
	setCityName("Micropolis");
	SetGameLevelFunds((short)sel);
      } else {
	LoadScenario((short)(sel - 2));
      }
      EditorView->tool_state = residentialState;
      CursorX = WORLD_X / 2; CursorY = WORLD_Y / 2;
      setSpeed(1);
      done = 1;
    }
  }
}

/* ---- built-in (embedded) city picker ------------------------------------- */

extern int EmbeddedCityCount(void);
extern const char *EmbeddedCityName(int i);
extern int LoadEmbeddedCity(char *name);

/* Scrollable list of the cities baked into the binary (cities dir).  Enter
 * loads the selected one from memory; it is then saveable to disk (Save As). */
void
vt_load_embedded_modal(void)
{
  int n = EmbeddedCityCount();
  int top, left, w, h, listh, i, ch, act;
  int sel = 0, off = 0, done = 0;
  char line[320];

  while (!done) {
    w = ScrW - 8; if (w > 48) w = 48; if (w < 24) w = 24;
    h = ScrH - 4; if (h > 26) h = 26; if (h < 8) h = 8;
    listh = h - 4;
    top = (ScrH - h) / 2; if (top < 0) top = 0;
    left = (ScrW - w) / 2; if (left < 0) left = 0;

    if (sel < 0) sel = 0;
    if (sel >= n) sel = n - 1;
    if (sel < off) off = sel;
    if (sel >= off + listh) off = sel - listh + 1;

    vt_frame(top, left, w, h, 0);
    vt_putn(top, left + 2, " Load Built-in City ", w - 4, VA_REV);

    for (i = 0; i < listh && off + i < n; i++) {
      const char *nm = EmbeddedCityName(off + i);
      int selrow = (off + i == sel);
      sprintf(line, " %.256s", nm ? nm : "");
      if ((int)strlen(line) > w - 2) line[w - 2] = 0;
      pad_to(line, w - 2);
      vt_putn(top + 2 + i, left + 1, line, w - 2, selrow ? VA_REV : 0);
    }

    vt_putn(top + h - 1, left + 2, " up/down  enter=load  esc=cancel ", w - 4, VA_BOLD);
    vt_present();

    act = 0;
    ch = vt_getkey(100);
    switch (ch) {
    case VK_NONE: break;
    case VK_UP: case 'k':   sel--; break;
    case VK_DOWN: case 'j': sel++; break;
    case '\n': case '\r':
      act = 1; break;
    case VK_ESC: case 'q':
      done = 1; break;
    }
    if (act) {
      const char *nm = EmbeddedCityName(sel);
      char buf[256];
      if (nm) {
	strncpy(buf, nm, sizeof(buf) - 1); buf[sizeof(buf) - 1] = 0;
	if (LoadEmbeddedCity(buf)) {
	  CursorX = WORLD_X / 2; CursorY = WORLD_Y / 2;
	  vt_set_status("Built-in city loaded.");
	} else {
	  vt_set_status("Could not load that city.");
	}
      }
      done = 1;
    }
  }
}
