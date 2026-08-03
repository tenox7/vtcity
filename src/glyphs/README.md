# tileeditor — VT City tile editor

A tiny tile-art editor for [VT City](../..), written in plain C (POSIX termios,
no dependencies). It browses and edits the game's 16×16 tile bitmaps, which live
in this directory as paged DECDLD soft-font files (`tiles-PP.vtfont`, 94 tiles
per page — see [FORMAT.txt](FORMAT.txt)). It replaces reaching for `vtfontmaker`
(which needs a VT525) with something that runs on plain Unix.

The edit grid is plain ANSI and works on any terminal; the live preview needs a
DRCS-capable terminal (VT320/330/340/420/510/520/525, RLogin, MLterm).

## Build

```sh
make            # -> ./tileeditor
make check      # parse/save round-trip test (no terminal needed)
```

## Use

```sh
./tileeditor                    # start on tiles-00.vtfont (tiles 0..93)
./tileeditor tiles-07.vtfont    # start on a specific page
```

Run it from this `glyphs/` directory so the page files resolve. The tool is
**tile-index aware**: it reads the page number from the filename
(`tiles-PP.vtfont` → tiles `PP*94 .. PP*94+93`) and the tile names from the
page's comment header, so it shows the real tile id and name — e.g. selecting
glyph 1 on page 7 reads `tile 658  industrial building`.

* **Browser** — a grid of the page's tiles, each a live one-cell DRCS thumbnail;
  a bold `>` arrow marks the selection and the status line names that tile (the
  header shows the page and tile range). Arrows (or `hjkl`) move; `[` / `]` step
  to the previous / next page; `z` toggles the zoom panel; `Enter` edits; `q`
  quits. A **2× zoom** of the selected tile (a 2×2 block of four DRCS cells, like
  the editor's) sits below the grid and follows the selection live. The zoom
  borrows 4 of the terminal's 94 soft-font slots, so while it's on a full
  94-tile page shows 90 thumbnails plus 4 `.` placeholders; press `z` to turn it
  off and get all 94 thumbnails back.
* **Editor** — arrows (or `hjkl`) move the cursor; `Space` toggles a pixel;
  `i` inverts, `c` clears; `s` saves the page file; `Esc`/`Enter` goes back.
  The preview panel re-uploads to the terminal on every change, so you see the
  true rendering as you draw. Nothing is written to disk until you press `s`;
  leaving with unsaved changes prompts, and discarding reverts the tile.

  The panel shows **1×** — the whole tile in a single DRCS cell — and **2×
  zoom** — the tile as a 2×2 block of four cells (its top-left / top-right /
  bottom-left / bottom-right 8×8 quadrants, each magnified to a full cell).

### Grid vs. preview shade

The edit grid uses the usual pixel-editor convention — a **set** pixel is a
bright block, an unset one a faint dot. The preview shows the same shape with
**inverted shade**, because vtcity paints tiles in reverse video (a set bit is
*ink*, drawn dark on light "paper"). Same geometry, opposite light/dark — the
preview is the authoritative "how it looks in the game" view.

## Why the preview is faithful

Every preview cell is produced by the **same period-2 resample the game uses**
(`region_glyph` here mirrors `half_glyph` in `../vt_term.c`). vtcity draws a
16×16 tile as two 8×16 halves resampled to the terminal cell (10×16 on a
VT420/520/525); feeding this resample those halves gives cells byte-for-byte
identical to what vtcity downloads — verified against the committed
`../../fontdemo420.vt`. The 1× preview feeds it the whole tile, the 2× zoom the
four 8×8 quadrants — all through that one resample.

Preview geometry defaults to 10×16. Override for other terminals:

```sh
./tileeditor -t 340     # VT330/340, 10×20
./tileeditor -t 320     # VT320, 15×12
./tileeditor -w 8       # exact-pixel width for an 8px cell
```

## Applying edits to the game

```sh
make apply        # == cd .. && make tileset && make
```

`make tileset` recompiles every `tiles-PP.vtfont` here into `../headers/vt_tiles.h`
(via `../mktileset.c`), then `make` rebuilds the game. Do **not** hand-edit
`../headers/vt_tiles.h` — it is generated from these files. See
[FORMAT.txt](FORMAT.txt) for the on-disk format and [INDEX.txt](INDEX.txt) for
the full tile → page/glyph/name map.
