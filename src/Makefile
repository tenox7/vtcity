# Makefile -- VT City (Micropolis for DEC VT300+ terminals), self-contained.
#
# No curses, no libraries beyond libm: the front end writes raw escape
# sequences (DRCS soft font + ANSI) straight to the terminal.
#
# Portability: the engine is K&R / ANSI-C89 with implicit-int returns.  Modern
# compilers need the MODERN flags below; on a real old Unix cc build with:
#     make MODERN=
MODERN = -std=gnu89 -Wno-implicit-int -Wno-implicit-function-declaration \
         -Wno-return-type -Wno-return-mismatch -Wno-int-conversion \
         -Wno-incompatible-pointer-types
CC = cc
CFLAGS = -O $(MODERN) -Iheaders -w
LIBS = -lm

ENGINE_OBJS = \
	s_alloc.o s_disast.o s_eval.o s_fileio.o s_gen.o s_init.o s_msg.o \
	s_power.o s_scan.o s_sim.o s_traf.o s_zone.o \
	g_ani.o w_con.o w_tool.o w_sprite.o w_budget.o w_eval.o w_keys.o \
	w_resrc.o w_update.o w_stubs.o w_util.o w_sound.o rand.o random.o

VT_OBJS = vt_main.o vt_term.o vt_render.o vt_input.o vt_status.o \
	vt_minimap.o vt_menu.o vt_dialogs.o vt_stubs.o

all: vtcity

vtcity: $(VT_OBJS) $(ENGINE_OBJS)
	$(CC) $(CFLAGS) $(VT_OBJS) $(ENGINE_OBJS) $(LIBS) -o vtcity

.c.o:
	$(CC) $(CFLAGS) -c $< -o $@

# GetResource() pulls the baked-in resources from this generated header.
w_resrc.o: headers/res_data.h

# The tile bitmaps are generated from the original Micropolis art.
vt_term.o vt_render.o: headers/vt_tiles.h

# Regenerate headers/res_data.h from ../res and ../cities (run only when those
# change; the generated header is committed so a normal build never invokes it).
genres: genres.c
	$(CC) -O -o genres genres.c

resdata: genres
	./genres headers/res_data.h res=../res city=../cities

# Regenerate headers/vt_tiles.h (tile bitmaps + half-tile tables) from the
# original Micropolis XPM art in priorart/, overlaying any hand-edited tiles
# from the glyphs/ pages.  The header is committed, so a normal build never
# needs priorart or this tool.
mktileset: mktileset.c
	$(CC) -O -o mktileset mktileset.c

tileset: mktileset
	./mktileset -o headers/vt_tiles.h -f glyphs -d ../fontdemo

# Re-seed the glyphs/ pages from the current art (run once to create them, or
# to reset).  Each glyphs/tiles-NN.vtfont holds 94 tiles as a soft font you
# edit with:  vtfontmaker glyphs/tiles-NN.vtfont
editfont: mktileset
	./mktileset -editfont glyphs

clean:
	rm -f *.o vtcity genres mktileset core

.PHONY: all clean resdata tileset editfont
