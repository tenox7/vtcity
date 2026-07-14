/* vt.h  --  shared declarations for the VT City front end.
 *
 * VT City renders Micropolis on DEC VT300-series (and later) terminals using
 * a DRCS soft font: one map tile = two adjacent soft-font characters, drawn
 * by writing raw escape sequences to the terminal.  No curses anywhere; the
 * backend (vt_term.c) keeps a cell buffer and sends minimal updates, which is
 * what makes the game playable over a 19200 baud serial line.
 *
 * Included by the vt_*.c files after "sim.h".  The simulation engine never
 * sees this header.
 */

#ifndef VT_H
#define VT_H

/* --- cell character sets --------------------------------------------------- */
#define VT_CS_ASCII 0			/* G0: normal text */
#define VT_CS_DRCS  1			/* G1: soft-font tile halves (vt_font.h) */
#define VT_CS_GFX   2			/* G2: DEC Special Graphics (lines) */

/* --- cell attributes (mono terminal: this is all we have) ------------------ */
#define VA_BOLD  1
#define VA_UNDER 2
#define VA_BLINK 4
#define VA_REV   8
#define VA_UI    16	/* not an SGR attr: marks always-visible UI tiles so
			 * their glyphs win cache slots over map demand */

/* DEC Special Graphics glyphs (use with VT_CS_GFX) */
#define VG_HLINE   'q'
#define VG_VLINE   'x'
#define VG_ULC     'l'
#define VG_URC     'k'
#define VG_LLC     'm'
#define VG_LRC     'j'
#define VG_LTEE    't'
#define VG_RTEE    'u'
#define VG_TTEE    'w'
#define VG_BTEE    'v'
#define VG_PLUS    'n'
#define VG_DIAMOND '`'
#define VG_CKBOARD 'a'
#define VG_DEGREE  'f'
#define VG_DOT     '~'

/* --- vt_term.c: terminal backend ------------------------------------------- */
extern int ScrH, ScrW;			/* screen size in character cells */
extern int VtHeadless;			/* -shot mode: no terminal I/O at all */

void vt_open(int fontsel, int gwidth, int noquery);	/* raw mode, probe,
					 * glyph geometry, screen setup */
void vt_close(void);			/* restore terminal state */
void vt_put(int y, int x, int ch, int cs, int attr);
void vt_puts(int y, int x, const char *s, int attr);	/* ASCII string */
void vt_putn(int y, int x, const char *s, int n, int attr);
void vt_fill(int y, int x, int w, int h, int ch, int cs, int attr);
void vt_frame(int y, int x, int w, int h, int attr);	/* box + cleared inside */
void vt_tile(int y, int x, int tile, int attr);	/* one map tile = 2 cells of
						 * original art (vt_tiles.h) */
void vt_flip_rev(int y, int x);		/* toggle reverse video on a cell */
void vt_present(void);			/* diff cur vs sent, emit, flush */
int  vt_line_slow(void);		/* recent frames were line-bound */
void vt_repaint(void);			/* force a full repaint next present */
void vt_shot(const char *path);		/* dump the cell buffer as ASCII */
void vt_bell(void);

/* keys returned by vt_getkey (plus plain ASCII chars) */
#define VK_NONE  (-1)
#define VK_ESC   27
#define VK_UP    0x1000
#define VK_DOWN  0x1001
#define VK_LEFT  0x1002
#define VK_RIGHT 0x1003
#define VK_F10   0x1004			/* F10 or the VT "Do" key */
int vt_getkey(int wait_ms);		/* decoded key or VK_NONE on timeout */

/* --- shared editor/view state (owned by vt_main.c) ------------------------- */
extern SimView *EditorView;		/* the single editor view */
extern int CursorX, CursorY;		/* cursor position in tile coords */
extern int ViewPanX, ViewPanY;		/* top-left visible tile */
extern int Quitting;

/* --- vt_render.c: editor viewport + tool palette --------------------------- */
extern int EdTop, EdLeft, EdW, EdH;	/* editor region (screen coords) */
extern int MinimapW;			/* right minimap panel width (0 = off) */
extern int ToolbarW;			/* left tool-palette width */
void vt_draw_editor(SimView *view);
void vt_draw_toolbar(SimView *view);

/* --- vt_dialogs.c ----------------------------------------------------------- */
void vt_budget_modal(void);		/* engine callback (w_budget.c) */
void vt_eval_modal(void);
void vt_graph_modal(void);
void vt_newgame_modal(void);
void vt_load_modal(void);		/* load .cty from disk (browser) */
void vt_load_embedded_modal(void);	/* load a baked-in example city */
void vt_save_modal(int saveas);
int  vt_prompt(char *title, char *buf, int buflen);

/* --- vt_menu.c --------------------------------------------------------------- */
int  vt_menu_active(void);
void vt_menu_enter(void);
int  vt_menu_key(int ch);		/* returns 1 if consumed */
void vt_menu_draw(void);

/* --- vt_minimap.c ------------------------------------------------------------ */
void vt_draw_minimap(void);		/* sets MinimapW, draws side panel */
void vt_draw_minimap_late(void);	/* narrow overlay, after the editor */
void vt_minimap_cycle(void);		/* 'm' key: cycle overlay/off */
void vt_minimap_close(void);
int  vt_minimap_on(void);

/* --- vt_status.c -------------------------------------------------------------- */
extern int NoticeActive;
void vt_set_status(char *msg);		/* transient status-line message */
void vt_clear_status(void);
void vt_draw_status(SimView *view);
void vt_auto_goto(int x, int y);	/* engine callback */
void vt_show_notice(int id);		/* engine callback */
void vt_draw_notice(void);
void vt_notice_dismiss(void);

/* --- vt_input.c --------------------------------------------------------------- */
extern int QueryActive;
char *vt_tool_name(int state);
int  vt_tool_from_key(int ch);		/* uppercase letter -> tool state, or -1 */
int  vt_toolbar_count(void);
int  vt_toolbar_state(int i);
char vt_toolbar_key(int i);
char *vt_toolbar_code(int i);
int  vt_toolbar_tile(int i);		/* button tile art, -1 = text only */
int  vt_toolbar_gridrows(void);
int  vt_toolbar_rowlen(int r);
void vt_tool_next(SimView *view);
void vt_tool_prev(SimView *view);
void vt_tool_select(SimView *view, int state);
void vt_apply_tool(SimView *view);
int  vt_tool_cost(int state);
void vt_draw_query(void);
void vt_query_dismiss(void);
/* engine callbacks (called from w_tool.c) */
void vt_show_zone_status(char *zone, char *s0, char *s1, char *s2,
			 char *s3, char *s4, int x, int y);
void vt_did_tool(char *name, int x, int y);

/* --- vt_main.c ----------------------------------------------------------------- */
void start_new_city_menu(void);
void vt_redraw(void);			/* rebuild the whole frame in the buffer */

#endif /* VT_H */
