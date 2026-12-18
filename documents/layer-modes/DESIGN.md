# Layer modes for the Neo6502, version 1: mode 9 (320x240x256) and mode 8 (640x480 text)

*In this repository: the firmware's code is `core/firmware/sources/hardware/layers` (and `text`),
the emulator's renderer is this directory's `ref.c`. The bench tests named below (`../mode8/test.py`,
`../mode9/test.py`, `costs.py`: the firmware's real Cortex-M0+ code run in an instruction-counting
simulator against `ref.c`) are a separate lab and are not in the repository.*

The executable form of this document is `ref.c`/`ref.h` (portable C, no SDK); where they
differ, fix one of them. `test.c` checks the rules and renders the sample PNGs. Build:
`gcc -O2 -Wall -std=c99 ref.c test.c -lz -lm -o test && ./test` (33 checks).

## 1. Model and why

**Mode 9 (main):** 320x240, 256 colours, each line sent twice. Core 1 draws up to **4 tile
layers** and the **objects** back to front into a 320-byte line of colour indices, then encodes
it once (SNES-style planes; the RRB principle, objects composited per line, stays inside).
**Mode 8 (second):** 640x480, one **80x60 text layer** in mode 7's format (split into two
windows), encoded directly by the 1bpp text kernel; **objects** (1bpp, transparent 4bpp) are
drawn over the finished TMDS line. Both: one register block, one object table, one cost rule
with each mode's constants; the copper list is mode 9's (mode 8, as built, ignores it).

How the 6502 describes moving things, judged by the numbers:

| | 6502 time to move N objects | 6502 RAM | core 1 parsing | flexibility |
|---|---|---|---|---|
| (a) RRB token rows (MEGA65) | an object crossing a row: delete + insert tokens in 2-3 rows, ~300 cycles; rows reserved for the worst case | 60 rows x 32 tokens x 4 B = 7.7 KB | every row's tokens (~10 clocks each) a frame | any per-row mix, text rows natural |
| (c) zone lists (7800 MARIA) | rebuild the zones an object touches every frame: (H+1) entries x ~40 cycles | 30 zones x 16 x 5 B = 2.4 KB + list | as (a) | as (a) |
| **(b) object table, core 1 sorts** | **4 byte stores (X, Y): ~30 cycles in assembly, 2 words in Forth** | **16 B an object: 2 KB for 128** | at FLIP: ~20k clocks in the blank; 12 a line per listed object | text at any X = a W x 1 object; layers + copper do the rest |

(b) is chosen: the 7 MHz 6502 does the least, core 1 has 360000 idle clocks in each vertical
blank. RRB token rows, zones with own plane lists, bitmap/plasma/affine (Mode 7) planes,
alpha and collisions are **not in version 1**; the layer type byte reserves codes for them (a
copper REG that switches a layer on/off or changes its map pointer replaces zones).

## 2. Memories and pointers

All data except what the 6502 changes every frame (registers, object table, copper list, scroll
tables) may live outside its 64 KB. One **20-bit far address**, 3 bytes (low, high, bank):

| far | memory | blitter bank (API group 12) | |
|---|---|---|---|
| `$00000-$0FFFF` | 6502 RAM (wraps at 16 bits) | `$00` | registers, objects, copper |
| `$10000-$17FFF` | gfxObjectMemory 32 KB | `$90`; file load to `$FFFF` | glyphs, 16x16 tiles |
| `$20000-$32BFF` | graphicsMemory 76800 B | `$80`/`$81` | tiles, maps, fonts |

**Mode 8 keeps the last 36 KB of the display memory for itself: `$29C00-$32BFF`** (the two
windows' colour tables, 16 KB each, and their fonts as the text kernel wants them, 2 KB each;
`H8_RESERVED8`). The firmware rewrites it at every FLIP; what a program puts there is lost, and a
map, font or glyph set there shows the firmware's tables (the reference renderer does not model
that: keeping out is the program's business). `$20000-$29BFF` (39936 B) is the program's.

Tile and glyph **sets** are a slot byte, far address = slot x 2 KB (`$00-$1F` 6502 RAM, `$20-$2F`
gfx RAM, `$40-$64` graphics RAM; `$FF` = firmware font). Limits while assets are there: no sprite
or tile API and no file load to `$FFFF` (gfx RAM); no drawing commands and no 320x240 console
output (graphics RAM: keep the console on mode 8's layer or off). Nothing is cleared on a mode
change; back in the 320x240 mode graphics RAM shows as pixels until cleared (assets there are
then lost), gfx RAM survives until sprites are loaded.

Suggested map (mode 9): graphics RAM `$20000` 4bpp 8x8 tile set (up to 1024 x 32 B),
`$28000` maps (64x32 cells = 4 KB each); gfx RAM `$10000` 16x16 tiles, `$17800` object glyphs
(slot `$2F`); 6502 RAM: registers 96 B, object table 2 KB, copper list, scroll tables.

## 3. Registers (96 bytes in 6502 RAM; its address to group 5 function 68)

All 8-bit stores. **Everything is latched together at a frame start after the 6502 writes FLIP**
(object table included); the mode byte is read every frame start. `*` = line register: a mode
9 copper REG/REGW may change it at a line (mode 8 has no line registers: all of them are
the frame's).

| off | name | | off | name | |
|---|---|---|---|---|---|
| 0 | MODE | 8 or 9 | 12 | COPPER | word, 0 = none |
| 1 | FLIP | `$01-$7F`: take all at the next frame start, core 1 writes 0; `$80+`: every frame | 14 | PALETTE | far to R[256],G[256],B[256], read each frame; bank `$FF` = firmware palette |
| 2 | STATUS | core 1, each frame start, of the frame just shown: bit 0 objects dropped, 1 pool full, 2 count clamped, 3 a layer left out, 4 (board) a tile or pointer led outside the memory | 17, 18 | CONSOLE, CONCOLOUR | mode 8, as mode 7 (writes layer 0) |
| 3 | DROPLINES | lines with drops (max 255) | 19 | SPLIT | word, mode 8: layer 1 from this line (>= 480 none) |
| 4 | DROPMIN | lowest object dropped, `$FF` none | 32+16n | layer n | 4 x 16 bytes, below |
| 5 | FRAME | +1 a frame | | | |
| 6 | IRQLINE | word: line interrupt, `$FFFF` none (frame interrupt at the blank) | | | |
| 8 | OBJTAB | word | | | |
| 10 | OBJCOUNT | 0..128 | | | |
| 11 | BACK* | mode 9: colour each line starts with | | | |

Layer: +0 TYPE* (0 off, 1 TILES (mode 9), 2 TEXT (mode 8), 3.. reserved), +1 FLAGS* (bit 0
transparent, 1 16x16 tiles (else 8x8), 2 8bpp (else 4bpp, high nibble left), 3 TABX), +2 MAP*
far, +5 SET*, +6 BASE* (colour offset), +7 SIZE* (mode 9: log2 map width bits 3..0, height
7..4, in tiles, the map wraps; mode 8: row stride, 0 = 80), +8 SCROLLX* word, +10 SCROLLY* word,
+12 AUX* far (mode 9 TABX: a signed word per screen line added to SCROLLX, at an even address; mode 8: colour map),
+15 OPAQUE* (mode 9: tiles >= this paint every pixel, 0 = none).

**Mode 9 tile map cell**, 2 bytes: bits 9..0 tile, 13..10 palette bank, 15..14 reserved (flips in
v2). Colour = BASE + 16 bank + nibble (4bpp; BASE a multiple of 16) or the byte (8bpp: BASE is not
used). Maps are at even addresses and at least 512 pixels wide (SIZE width 6, or 5 for 16x16, at
least). A tile number or pointer that leads outside the memories draws nothing sensible but
harms nothing (the board stops that line's drawing and sets STATUS bit 4). Transparent layer: tile 0 is
empty (skipped), pixel value 0 is not painted, except in tiles >= OPAQUE (fast copy). Opaque
layer: every pixel painted. Pixel (x, y) of the layer = map pixel ((x + SCROLLX + TABX[y]) mod
width, (y + SCROLLY) mod height).

**Mode 8 text** (as built, `sources/hardware/layers/lay8.c`): layers 0 and 1 only, TYPE 2; layer 1
shows from line SPLIT on (if it is on and SPLIT < 480), layer 0 above it. Mode 7's cells (character
byte in MAP; colour byte in AUX, ink low / paper high nibble; AUX 0 = no colour bytes: `$0F`);
colours = (BASE + nibble) & 255, a window of 16 for each layer; font = SET, 8 bytes a character,
bit 7 left, in any of the memories (`$FF` the firmware's); SIZE = bytes from a row to the next, 0 =
80. Line y shows map row v>>3, glyph line v&7 with v = y + SCROLLY (layer 1: y - SPLIT + SCROLLY;
SCROLLY a signed word); no horizontal scroll, SCROLLX is not used. Where no text layer is, the line
is colour 0. Fonts and colours are read at the FLIP (a font or palette changed later shows after
the next FLIP); maps and colour bytes while the line is made. **A row's 80 bytes must not run over
the end of its memory** (the firmware reads straight on, the reference wraps).

## 4. Objects (16 bytes; both modes; the mode's pixels)

| off | | off | |
|---|---|---|---|
| 0 | X, signed word | 9 | FLAGS: bits 1..0 depth 0 1bpp (8 B a glyph), 1 4bpp (32 B), 2 8bpp (64 B); 2 flip X; 3 flip Y; 4 opaque; 6..5 LAYER; 7 hide |
| 2 | Y, signed word | 10 | COLOUR: 1bpp ink; 4bpp: COLOUR + nibble; 8bpp: the byte |
| 4 | MAP far: glyph numbers, a byte per 8x8 cell, row-major | 11 | PAPER (1bpp opaque) |
| 7 | W cells (0: none) | 12 | SET slot |
| 8 | H cells | 13 | STRIDE map bytes a row, 0 = W; +14, +15 the program's |

Mode 9: no opaque objects (flag 4 is ignored); the firmware font (`$FF`) only for 1bpp.
**Mode 8 (as built):** 1bpp transparent, 1bpp opaque (0 bits are PAPER) and 4bpp transparent
objects; 8bpp objects and 4bpp ones with flag 4 are not shown (and cost nothing); 4bpp colour =
(COLOUR + nibble) & 255; LAYER is not used. Glyph sets are as in mode 9 (1bpp bit 7 left, 4bpp
high nibble left); a 4bpp set is read a word at a time, which every slot address allows. A colour
is sent as its three levels' own symbols (as the text's colours are: `text_zsym`), no dither.
Flip X mirrors the whole object (cells reversed and mirrored), flip Y likewise. Transparent: 0
bits / nibble 0 / byte 0 not painted. Clipped at all edges; a cell counts if any pixel is
visible. **Priority**: object 0 is in front; mode 9 draws the objects of LAYER d right after
layer d (behind layers d+1..3), mode 8 all in front of the text. Text at any X = a 1bpp object
of W x 1 cells with the firmware font.

## 5. Per-line cost rule and overload (deterministic, never by measured time)

Costs are bench clocks with named constants in `ref.h` (estimates until the kernel agents
measure; firmware and ref change together). Per line:

`budget = B - copper - fixed - CAND x objects listed in the band` (mode 9; mode 8 below), with
`copper = 50 + 50 if the list is due + 100 x commands run + 600 x GRAD/TABLE started + 170 x GRAD/TABLE running`
(a passed WAIT counts as a command; a WAIT/SKIP that waits and END are in the 50s; checked against
the bench on 31700 lines of random lists in effects/test.py: idle 13, WAIT + SET 163, WAIT + REG 135,
8 SETs 656, a GRAD running 127 (its last line 163), a GRAD start ~500).

- Mode 8, **as built and measured** (firmware `lay8.c` `L8C_*` = `ref.h` `H8_COST8_*`; `../mode8/test.py`
  checks every line, `../mode8/costs.py` measures the parts): a line may take **6700** clocks of its
  8000 (the queue and the interrupts take the rest). `budget = 6700 - 285 (the line's own work) -
  4610 (a line of text) or 1420 (colour 0, no text) - 21 x objects listed in the band`. No copper.
  Object cost = 200 + 126 a cell (1bpp), 450 + 85 a cell (1bpp opaque), 200 + 188 a cell (4bpp),
  a cell = 8 pixels of which any is on the line's 640 (an object at an X that is not a multiple of
  8 is charged as it lies; the drawing of its two ends is in the constants). **Over text 1805 are
  left**: one transparent label of 12 characters, an opaque one of 15, 3 objects of 2 cells (1bpp
  or 4bpp), 5 of one 1bpp cell, or 8 cells of 4bpp in one object. **Without text 4995**: 37 cells of
  1bpp in one object (53 opaque), 25 of 4bpp, 10 objects of 2 cells 1bpp, 8 of 4bpp. Measured: a
  line of text and no object 4772; over 128 random scenes of 2 frames (122880 lines) the worst line
  6598, the mean 5002, and no line took more than the rule counted for it (nearest: 22 less).
  **With sound over HDMI on the limit is 6080** (the interrupt makes a data island: 620 clocks
  more): over text 1185 are left, without text 4375. `../mode8/test.py --hdmi-sound`: the worst
  line 6049; with the loop and the interrupt 7821 of the 8000 (7761 without sound).
- Mode 9, **as built and measured** (firmware `sources/hardware/layers`, `../mode9/test.py`):
  B = (16000 - 1300 loop and interrupts) / 1.05 - encode 4100 = **9900**. Fixed: BACK fill 250 if no
  opaque layer is on. An opaque layer: 1950 / 1550 / 750 / 520 (4bpp 8x8, 4bpp 16x16, 8bpp 8x8, 8bpp
  16x16). A transparent layer: 780 / 550 / 780 / 550 plus 80 / 123 / 50 / 92 for each tile of the line
  that is not tile 0, plus 450 (8x8) or 250 (16x16) on a line where those tiles are counted (line 0,
  and when the line's first map cell is another than on the line before, or the copper wrote the
  layer's registers). A layer the copper wrote: 300. Object: 205 + per visible cell 45 (1bpp) / 66
  (4bpp) / 53 (8bpp); 25 for each object listed in the band. So over an opaque 8bpp 16x16 layer
  about 29 objects of 16x16 fit on a line (8bpp: 311 each); a status line as a layer costs 780 on
  the lines where it is empty. **With sound over HDMI on, loop and interrupts are 2430** (an
  island in each of the two lines: 1124 more), so **B = 8823**.
- The budget follows the switch (sound group, function 10): the firmware takes it at the frame
  start (`LAY8Frame`, `LAYFrame`), the reference renderer from `hdmiSound` in its state, set
  before `h8FrameStart` (0 after `h8Init`; the emulator leaves it 0).
- Mode 9's rule is **not an upper bound** as mode 8's is: in the bench one line in six takes more
  than the rule counted (99 % of the lines within 400 clocks, the most seen 969, on lines with
  few objects and any number of layers), so a line the rule lets fill up can come out over the 16000 by the estimate above
  (bench x 1.05 + loop and interrupts). `../mode9/test.py` counts such lines: over 160 random
  scenes (76800 lines) 10 without sound (the worst 16228), 114 with sound (the worst 16551: the
  smaller budget fills up more often, with the layers alone). Open: a reserve in B, or the
  constants of the layers.

**Rule:** walk the line's band list in table order; an object on this line is accepted while
`used + cost <= budget`; the **first that does not fit and every later one are dropped on this
line** (prefix: object 0..k are guaranteed), STATUS bit 0 set, DROPLINES counted, DROPMIN
lowered. Mode 9 layers: nothing under the highest opaque layer is drawn (or charged); from there
up, a layer whose cost does not fit in what is left is not drawn on that line (STATUS bit 3).
Measured on 172800 random lines: no line over 14600 clocks.

## 6. Core 1 scheduler (one Cortex-M0+ core; core 0 drives the 65C02 bus)

**Vertical blank** (360000 clocks), in this order, then the frame interrupt (so a handler sees
FLIP = 0 and fresh STATUS): (1) write STATUS, DROPLINES, DROPMIN, FRAME; (2) if FLIP (or
first frame, new mode or address): copy the 96-byte block, clear FLIP unless bit 7, snapshot
the objects (14 B each: visible cells, cost), build the band lists: a counting sort of object
numbers into a **768-entry pool** by 8-line band (30 bands in mode 9, 60 in mode 8), table
order inside a band; an object that would overflow the pool is left out (STATUS bit 1) - about
20k clocks; (3) copy the latched block to the live block (copper changes last one frame), build
the live RGB palette (256 x 3, the copper reads and writes it) and its symbol table, 256 entries
of 16 bytes {B, G, R, 0} (from PALETTE or the firmware palette; a word is a pair of the 132
levels' symbols whose mean is nearest, ~15k), then `fx_copper_frame`; (4) mode 8 instead of (3),
at a FLIP only: the palette's symbols (one symbol of each level, 272 entries: 16 more so that a 4bpp
object's COLOUR + nibble needs no wrap), each window's font turned into the kernel's layout and its
colour table built (`text_build_table`, 29k clocks each; window 1 shares window 0's if SET and BASE
are the same). Worst frame set-up in the bench: 225k of the 360k clocks.

**Each line:** the copper (`fx_copper_line`, effects/: format below, its cost by the rule);
compute the budget; walk the band (12 clocks a listed
object), keep the accepted numbers (<= 128 B on the stack). Mode 9: fill BACK, for layer 0..3:
tile kernel (opaque copy / keyed / 4bpp expand), then that layer's accepted objects, highest
number first; encode 320 indices to 3 lanes. Mode 8: `text_line` (4606 clocks; the kernel without
row records, as no RAM is left for them) or a fill with colour 0, then `m8_objects`
(`lay8_kernel.S`) puts the accepted objects onto the TMDS words, last first: each object's row is
first gathered into a stream of groups of 8 screen pixels (a byte, or a word of 8 nibbles; flip and
the X's low 3 bits are done there, so the drawing has no clipping and no odd/even X case), then
drawn two pixels a word: 1bpp transparent with the ink's symbols in registers, 1bpp opaque from a
record of 16 words (the 4 pairs x 3 lanes) made on the stack, 4bpp from the palette's symbols.
The glyph sets are used as they are (no flipped kinds, no converted copies). Queue the buffer; at
IRQLINE the line interrupt.

**Fit with the present loop** (`dvi_320x240x256.cpp`): the mode is chosen at the blank as now:
0 / 1-6 the 320x240 frame buffer, 7 mode 7, **8** the 640 path (`dvi_vertical_repeat` 1, 480
lines), **9** the 320 path (repeat 2, 240 lines of 16000). `RSCHiresRegisters` returns the block
for modes 7-9.

| main RAM (core 1) | bytes |
|---|---|
| latched + live block | 192 |
| object snapshot 128 x 16 | 2048 |
| band pool + 61 starts | 890 |
| palette symbols 256 x 16 (line_lut320's table) + live RGB 256 x 3 | 4864 |
| copper state, pair LUT, reciprocals | 168 + 1024 + 514 |
| mode 9 line buffer(s) 2 x 320 | 640 |
| mode 8 layer 1 text rows (layer 0 as mode 7) | ~400 |
| **total** | **~10.8 KB of ~20 KB** |

**Mode 8 as built** takes its RAM from what is there: the work area (2052 B: band pool, live
registers, RGB palette, windows) lies over mode 7's tables / mode 9's work area, the objects (24 B
each) where the sprites are, the stream of an object's row in mode 9's line, the colours' symbols
in `colourTable` (16 entries longer: +256 B). New main RAM: 952 B (764 B without HIRES_STATS), of
which 616 B the line loop in `core1_main`. Scratch X: 2576 B more (`LAY8Line`, `m8_objects`,
`m8_fill`, `text_line`), 2912 B + the 960 B stack of 4096. Display memory: the 36 KB of section 2.

Scratch X holds the hot kernels (tile copy/keyed/4bpp, object 1/4/8bpp with flip, encoder);
their sizes come from the kernel agents.

**Read timing** (tests keep data static within a frame): maps, glyphs and tiles are read while
the line is made (mode 8 too: characters, colour bytes, object maps and glyphs). Mode 8's palette
and fonts are read at the FLIP only.

### Copper list (in 6502 RAM at COPPER; effects/setup.c, kernel.S; ref.c `copperLine`)

**Mode 9 only.** Mode 8 as built ignores the list (no colour changes, no register writes, no
cost): a colour of a text window is 16 of the 256 slots of its 16 KB table, 1700 clocks to change
at best (4033 as `text_set_colour` is), and a line of text leaves 1805. Colours by line in mode 8:
the two windows (SPLIT) with a BASE and a font each.

Commands of 1 to 5 bytes; n = low nibble, entry e = (BANK + n) & 255:

| bytes | command | |
|---|---|---|
| `00` | END | nothing more this frame (so is an unknown command) |
| `01 lo hi` | WAIT line | the commands after it run from that line (at once if it has passed) |
| `02 n` | SKIP n | wait n lines (0 = 256) |
| `03 lo hi` | JUMP addr | |
| `04 b` | BANK b | entry base for what follows (0 at a frame start) |
| `1n r g b` | SET | entry e = RGB from this line |
| `2n k r g b` | GRAD | entry e from its colour now to RGB in k lines (0 = 256), by itself; the list goes on at once |
| `3n k lo hi` | TABLE | entry e takes an RGB triple a line from addr for k lines, from this line |
| `40 o v` | REG | live register o = v, if o is a line register of the mode (section 3), else ignored |
| `41 o lo hi` | REGW | o, o+1 = lo, hi (each byte only if a line register) |

At most 8 commands run a line (a passed WAIT counts, a WAIT/SKIP that waits and END do not), the
rest on the next lines; at most 4 GRAD/TABLE run at once (a 5th takes the 4th's place); a new
one or a SET on the same entry stops the old. Lines are the lines made (0..479 / 0..239). Raster
bars: `01 y 00 1n r g b` a line or a TABLE; a backdrop gradient over 480 lines: 4 GRAD, 31 bytes,
170 clocks a line by the rule and no pixel work.

## 7. The 6502 side (Tali Forth 2: `layers.fs`)

Set-up of the common case (2 tile layers, objects, a score line) is ~15 stores; per frame only
scroll values and object X/Y: `hr-wait  ( move )  hr-flip`. Words: `hires8 lores9 layers-off`,
`hr-flip hr-wait hr-auto`, `objects ( n -- )`, `obj-xy! ( x y n -- )`, `obj-shape! ( map bank
w h n -- )`, `obj-look! ( flags colour set n -- )`, `obj-hide obj-show ( n -- )`, `tiles ( map
bank size set flags n -- )`, `text ( map bank colours bank n -- )`, `scroll! ( x y n -- )`,
`base! ( colour n -- )`, `split! ( line -- )`, `copper! ( list -- )`, `status ( -- c )`,
`drops ( -- n )`. Assets go in with the blitter (group 12) or a file load to `$FFFF`.

## 8. Samples (generated art)

`m9_layers_f000.png`, `m9_layers_f120.png` (opaque 4bpp hills with a per-line scroll table,
transparent 8bpp 16x16 clouds, transparent 4bpp trees and grass, 32 objects: 30 on one wave,
2 behind the trees, a 1bpp score line; copper sky: 476 + 106 tiles), `m8_sprites_f000/060/120.png`
(text in graphics RAM, split status panel from 6502 RAM, 12 bouncing objects clipped at the edges;
its copper list is ignored), `m8_split.png` (two windows, each with its font and 16 colours; text
objects, opaque and transparent, over them), `m8_overload.png` (40 balls of 2x2 4bpp cells on lines
196-219: one kept a line, the rest dropped). `m8_copper.png` is from before mode 8 was built
(a copper in mode 8) and no longer made.

## 9. State

Mode 9 is in the firmware (core 1: `sources/hardware/layers/`), tested against `ref.c` in the
M0+ bench (`../mode9/test.py`: colour numbers of every line, the colour table, the registers, and
the clocks against the rule). Its RAM is borrowed: the work area lies over mode 7's tables, the
objects where the sprites are (24 B each), the firmware font over a retro screen table; the
console and sprite functions keep off while it is on (`RSCLayerMode`). Open: tile flips (v2), 16
pixel glyph cells, a faster object path (accept and list in one assembler pass: about 60 clocks an
object less).

Mode 8 is in the firmware too (`lay8.c`, `lay8.h`, `lay8_kernel.S`; the emulator has it from
`ref.c`), tested against `ref.c` in the bench (`../mode8/test.py`: every TMDS word of every line
and lane, guard words, the clocks of every line against the rule and the 6700). **Not run on a
board yet**: the 6700 limit, the hard fault path (STATUS bit 4) and the picture itself are
unproven there. Not built: copper in mode 8, 8bpp and opaque 4bpp objects, horizontal scroll,
the console and cursor in mode 8. Open: `text_line_rec` (about 200 clocks a line less, needs
1.3-2.6 KB for records), a cheaper colour change for a mode 8 copper.
