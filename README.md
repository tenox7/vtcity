# VT City — Micropolis (SimCity) for DEC VT terminals

A port of [Micropolis](https://github.com/SimHacker/micropolis/) (the open
source SimCity Classic) to real DEC video terminals — VT320, VT330, VT340,
VT420, VT520 — using **DRCS downloadable character sets**.  Every map tile is
drawn as two adjacent soft-font characters carrying the ORIGINAL 2-bit
Micropolis tile bitmaps: one 16×16 tile splits into two 8×16 halves.

![kamakura on a VT420](screenshots/kamakura.png)

The terminal's 94 DRCS slots are managed as a **streaming glyph cache**: tile
art is downloaded on demand, one DECDLD character (~40 bytes) at a time as the
map scrolls, most-needed first, and cells whose glyph is still queued borrow
the closest resident art until it lands.  A screen converges to pixel-exact
original graphics — zones, plants, bridges, helicopters — within a moment,
even over a serial line.

No ncurses, no termcap: the front end writes raw escape sequences and keeps a
diffed cell buffer, so frames cost a handful of bytes and the game is playable
at 19200 baud.  The original simulation engine is preserved as-is.

## Requirements

A terminal with DRCS soft-font (DECDLD) support:

- Real hardware: VT320, VT330/VT340 (native 10×20 full-cell font), VT382,
  VT420, VT510/520/525.
- Emulators: RLogin, MLterm, and others that implement DECDLD.  (xterm and
  most modern emulators do **not**.)

The terminal is probed with DA1/DA2 at startup and the glyph geometry is
chosen automatically: 10×16 for VT420/VT520 and emulators, 10×20 for
VT330/VT340, 15×12 for the VT320 — glyphs fill the whole character cell so
tiles touch seamlessly, with the art gently stretched to fit.

If your emulator's character cell is really 8 or 9 pixels wide, `-w 8` or
`-w 9` renders the tile art with no stretching at all (a narrower glyph than
the cell shows as a thin gap between columns, so pick the width that matches
your font — `cat fontdemo420w8.vt` / `fontdemo420w9.vt` / `fontdemo420.vt`
and compare).

## Building

```sh
cd src && make
```

All assets (scenarios, cities, the tile bitmaps) are baked into the binary.
To regenerate the tile data from the original Micropolis art:
`make tileset` (needs the `priorart/` tree; the generated header is committed).

Try the soft font on your terminal without running the game:
`cat fontdemo420.vt` (or `fontdemo340.vt` / `fontdemo320.vt`).

## Running

```sh
./vtcity                        # new random city
./vtcity ../cities/bruce.cty    # load a city file
./vtcity -t 340                 # skip probing, force the VT330/340 geometry
./vtcity -w 9                   # exact-pixel glyphs for a 9px-cell emulator
./vtcity -noquery               # no DA probes (dumb serial multiplexers)
```

## Playing

| keys | action |
|------|--------|
| arrows / `hjkl` | move the cursor |
| Shift + letter  | pick a tool (see palette) |
| Enter           | build at the cursor |
| `[` `]` / Tab   | cycle tools |
| `m`             | cycle overview map / overlays |
| space           | pause · `0`–`3` set speed |
| Esc / F10 / Do  | menu bar |
| `g`             | new city · `q` quit |

## Screenshots

Pixel-exact VT420 captures, taken with the
[ezalb](https://github.com/tenox7/ezalb) emulator running the original DEC
firmware ROM.

The overview map (`m`) rendered in plain text alongside the tile editor:

![overview map](screenshots/overview.png)

kowloon, with a notice popping up over the editor:

![kowloon](screenshots/kowloon.png)

deadwood, a Dec 1900 frontier grid on the edge of the forest:

![deadwood](screenshots/deadwood.png)

radial:

![radial](screenshots/radial.png)

## Legal

Fork of Open Source Micropolis, based on SimCity Classic from Maxis, by Will
Wright — https://github.com/SimHacker/micropolis/

- License: GPL (version 3 or later)
- Copyright (C) 1989 - 2007 Electronic Arts Inc.
