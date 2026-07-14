/* vt_status.c  --  the bottom message line (transient status / scrolling
 * advisory) and the disaster/milestone notice popup.
 */

#include "sim.h"
#include "vt.h"

extern char LastMessage[256];		/* s_msg.c: current advisory text */
extern short HaveLastMessage;

/* ---- transient status message (tool feedback etc.) ----------------------- */

static char StatusMsg[128] = "";

void
vt_set_status(char *msg)
{
  strncpy(StatusMsg, msg ? msg : "", sizeof(StatusMsg) - 1);
  StatusMsg[sizeof(StatusMsg) - 1] = 0;
}

void
vt_clear_status(void)
{
  StatusMsg[0] = 0;
}

/* ---- the status line ------------------------------------------------------ */

void
vt_draw_status(SimView *view)
{
  int y = ScrH - 1;
  char buf[300];

  vt_fill(y, 0, ScrW, 1, ' ', VT_CS_ASCII, 0);
  if (StatusMsg[0]) {
    sprintf(buf, " * %s", StatusMsg);
    vt_putn(y, 0, buf, ScrW - 1, VA_BOLD);
  } else if (HaveLastMessage && LastMessage[0]) {
    sprintf(buf, " > %s", LastMessage);
    vt_putn(y, 0, buf, ScrW - 1, 0);
  } else {
    vt_putn(y, 0,
      " SHIFT+letter=tool  arrows=move  enter=build  m=map  space=pause  q=quit",
      ScrW - 1, 0);
  }

  /* horizontal scroll thumb across the editor's x-range */
  {
    int tiles = EdW / 2, sl, sx, i;

    if (tiles < 1) tiles = 1;
    if (tiles < WORLD_X && EdW > 1) {
      sl = EdW * tiles / WORLD_X;
      if (sl < 1) sl = 1;
      sx = EdLeft + (EdW - sl) * ViewPanX / (WORLD_X - tiles);
      for (i = 0; i < sl && sx + i < ScrW; i++)
	vt_flip_rev(y, sx + i);
    }
  }
}

/* ---- auto-goto (engine callback from DoAutoGoto) ------------------------- */

void
vt_auto_goto(int x, int y)
{
  if (x < 0) x = 0; if (x > WORLD_X - 1) x = WORLD_X - 1;
  if (y < 0) y = 0; if (y > WORLD_Y - 1) y = WORLD_Y - 1;
  CursorX = x;
  CursorY = y;
}

/* ---- notice popup (engine callback from DoShowPicture) ------------------- */

int NoticeActive = 0;
static char NoticeText[256];

void
vt_show_notice(int id)
{
  if (!DoNotices) return;		/* Options > Notices disables popups */
  NoticeText[0] = 0;
  if (id > 0 && id < 50)			/* stri.301 has 64 entries;
						 * 43/44 = meltdown, riots */
    GetIndString(NoticeText, 301, id);

  if (NoticeText[0] == 0)
    sprintf(NoticeText, "Event #%d", id);
  NoticeActive = 1;
  vt_bell();
}

void
vt_notice_dismiss(void)
{
  NoticeActive = 0;
}

void
vt_draw_notice(void)
{
  int w, h = 5, top, left, len;

  if (!NoticeActive) return;
  len = (int)strlen(NoticeText);
  w = len + 6;
  if (w > ScrW - 4) w = ScrW - 4;
  if (w < 20) w = 20;
  top = ScrH / 3;
  left = (ScrW - w) / 2;
  if (left < 0) left = 0;

  vt_frame(top, left, w, h, VA_BOLD);
  vt_putn(top + 1, left + 2, "! NOTICE !", w - 4, VA_BOLD | VA_REV);
  vt_putn(top + 2, left + 2, NoticeText, w - 4, VA_BOLD);
  vt_putn(top + 3, left + 2, " press any key ", w - 4, 0);
}
