CC     ?= cc
CFLAGS ?= -O2 -Wall -Wextra

tileeditor: tileeditor.c
	$(CC) $(CFLAGS) -o $@ $<

# round-trip a page through the parser (no terminal needed); must be identical
check: tileeditor
	./tileeditor -c tiles-00.vtfont | diff - tiles-00.vtfont && echo "round-trip OK"

# rebake the edited tiles into the game (mktileset reads every page here)
apply:
	$(MAKE) -C .. tileset && $(MAKE) -C ..

clean:
	rm -f tileeditor

.PHONY: check apply clean
