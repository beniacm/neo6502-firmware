/*
 * ref.h - reference renderer for the Neo6502's layer modes, version 1 (DESIGN.md).
 *
 *   mode 9: 320x240, 256 colours: up to 4 tile layers and the objects, drawn back to front
 *           into an 8bpp line buffer, encoded once (each line sent twice).
 *   mode 8: 640x480: an 80x60 text layer (mode 7's format) in two windows, encoded directly,
 *           objects of 1 or 4 bits a pixel composited onto the finished line. No copper.
 * Both: one register block, one object table, one cost rule; mode 9 has the copper list.
 *
 * Portable C99, no SDK. The emulator draws modes 8 and 9 with it; core 1 is tested against it.
 *   H8State s; h8Init(&s, firmwareFont);
 *   each frame: h8FrameStart(&s, &mem, regs, palette);           (the vertical blank)
 *               for y = 0 .. s.height-1: h8Line(&s, &mem, y, rgb, idx);   (s.width pixels)
 * Sound over HDMI: while the board sends it a line has less time, and so a smaller budget for
 * layers and objects. s.hdmiSound says so: 0 after h8Init (the emulator leaves it), set it to 1
 * before a h8FrameStart to draw what the board draws with the sound on; it holds for that frame.
 */
#ifndef H8_REF_H
#define H8_REF_H

#include <stdint.h>

/* ---- Memories: one 20-bit "far" address space --------------------------------------------- */
/*  $00000-$0FFFF 6502 RAM (a far address in it wraps at 16 bits)    blitter bank $00          */
/*  $10000-$17FFF gfxObjectMemory, 32 KB                             blitter bank $90          */
/*  $20000-$32BFF graphicsMemory, 76800 bytes                        blitter banks $80/$81     */
/*  Anything else reads 0. A far pointer is 3 bytes: address low, high, bank 0..3.             */
typedef struct {
    uint8_t       *cpu;         /* 65536; core 1 writes FLIP and the status bytes here         */
    const uint8_t *gfx;         /* 32768                                                       */
    const uint8_t *vram;        /* 76800                                                       */
} H8Mem;
#define H8_GFX_SIZE     32768
#define H8_VRAM_SIZE    76800
/* Tile and glyph sets are named by a slot, far address = slot x 2 KB: $00-$1F 6502 RAM,
 * $20-$2F gfxObjectMemory, $40-$64 graphicsMemory. $FF = the firmware font (1bpp).
 * Mode 8 on the board keeps its tables in the last H8_RESERVED8 bytes of graphicsMemory
 * ($29C00-$32BFF): what a program puts or points there is its own problem (not checked here). */
#define H8_RESERVED8    36864
#define H8_SET_FIRM     0xFF

/* ---- Register block: 96 bytes in 6502 RAM, its address to group 5 function 68 ------------ */
#define H8R_MODE        0   /* 8 or 9, read every vertical blank                              */
#define H8R_FLIP        1   /* $01-$7F: latch everything at the next frame start, core 1      */
                            /* writes 0; $80-$FF: latch at every frame start                  */
#define H8R_STATUS      2   /* written by core 1 at each frame start, about the frame just    */
#define H8R_DROPLINES   3   /* shown: H8S_*, lines that dropped objects (max 255), lowest     */
#define H8R_DROPMIN     4   /* object number dropped ($FF none), frame counter               */
#define H8R_FRAME       5
#define H8R_IRQLINE     6   /* word: line interrupt, $FFFF = vertical blank only              */
#define H8R_OBJTAB      8   /* word: object table (6502 RAM)                                  */
#define H8R_OBJCOUNT   10   /* 0..H8_OBJ_MAX                                                  */
#define H8R_BACK       11   /* * mode 9: the colour each line starts with                     */
#define H8R_COPPER     12   /* word: copper list (6502 RAM), 0 = none (mode 9; mode 8 has none) */
#define H8R_PALETTE    14   /* far: R[256], G[256], B[256], read each frame start; bank byte  */
                            /* $FF = the firmware's palette                                   */
#define H8R_CONSOLE    17   /* mode 8: console flags (as mode 7; it writes layer 0)           */
#define H8R_CONCOLOUR  18   /* mode 8: console attribute byte                                 */
#define H8R_SPLIT      19   /* word, mode 8: layer 1 replaces layer 0 from this line (>=480: no) */
#define H8R_LAYER      32   /* 4 layers of 16 bytes                                           */
#define H8_LAYERS       4
#define H8_LAYERSIZE   16
#define H8_REGS        96
#define H8L_TYPE        0   /* * H8T_*                                                        */
#define H8L_FLAGS       1   /* * H8LF_*                                                       */
#define H8L_MAP         2   /* * far: mode 9 tile map; mode 8 characters                      */
#define H8L_SET         5   /* * tile set / font slot (mode 8: 8 bytes a character, bit 7 left) */
#define H8L_BASE        6   /* * colour base: added to 4bpp tile colours (mode 9: a multiple  */
                            /*   of 16; 8bpp tiles: not used) / to text ink and paper         */
#define H8L_SIZE        7   /* * mode 9: log2 map width (bits 3..0), height (7..4) in tiles;  */
                            /*   at least 512 pixels wide (6 or 5) whatever is set.           */
                            /*   mode 8: row stride in characters, 0 = 80                     */
#define H8L_SCROLLX     8   /* * word, pixels (mode 9)                                        */
#define H8L_SCROLLY    10   /* * word, lines                                                  */
#define H8L_AUX        12   /* * far: mode 9 X scroll table (TABX), mode 8 colour map         */
#define H8L_OPAQUE     15   /* * mode 9: tiles >= this paint every pixel; 0 = none            */
/* "*": mode 9 copper entries may write these (and BACK) at any line. Mode 8 has no line registers. */

#define H8T_OFF         0
#define H8T_TILES       1   /* mode 9                                                         */
#define H8T_TEXT        2   /* mode 8: characters + colour bytes (ink low, paper high nibble) */
/* 3.. reserved: bitmap, plasma, affine (Mode 7), token rows, other text formats.            */
#define H8LF_TRANSP     0x01 /* tile 0 and colour 0 pixels are not painted                    */
#define H8LF_TILE16     0x02 /* 16x16 tiles, else 8x8                                         */
#define H8LF_8BPP       0x04 /* 8bpp tiles, else 4bpp (high nibble left)                      */
#define H8LF_TABX       0x08 /* AUX: a signed word per screen line, added to SCROLLX          */
/* Tile map cell, 2 bytes: bits 9..0 tile, 13..10 palette bank, 15..14 reserved (0).
 * Colour: 4bpp BASE + 16 x bank + nibble; 8bpp BASE + value. */

#define H8S_LINE        0x01 /* a line dropped objects                                        */
#define H8S_POOL        0x02 /* the band lists were full: objects left out of the frame       */
#define H8S_COUNT       0x04 /* object count above H8_OBJ_MAX                                 */
#define H8S_LAYER       0x08 /* mode 9: a layer did not fit in the time of a line             */
#define H8S_FAULT       0x10 /* mode 9, board only: a tile or pointer led out of the memory   */

/* ---- Object entry: 16 bytes, both modes, in the mode's pixels ---------------------------- */
#define H8O_X           0   /* word, signed                                                   */
#define H8O_Y           2   /* word, signed                                                   */
#define H8O_MAP         4   /* far: glyph numbers, a byte a cell, row-major                   */
#define H8O_W           7   /* width in cells of 8 pixels (0: not shown)                      */
#define H8O_H           8   /* height in cells of 8 lines                                     */
#define H8O_FLAGS       9   /* H8F_*                                                          */
#define H8O_COLOUR     10   /* 1bpp ink; 4bpp: COLOUR + nibble (mod 256); 8bpp: unused        */
#define H8O_PAPER      11   /* mode 8, 1bpp opaque: paper                                     */
#define H8O_SET        12   /* glyph set slot                                                 */
#define H8O_STRIDE     13   /* map bytes a row, 0 = W                                         */
#define H8_OBJSIZE     16   /* +14, +15 belong to the program                                 */
#define H8F_DEPTH       0x03 /* 0 = 1bpp (8 bytes a glyph), 1 = 4bpp (32), 2 = 8bpp (64, mode 9) */
#define H8F_FLIPX       0x04
#define H8F_FLIPY       0x08
#define H8F_OPAQUE      0x10 /* mode 8, 1bpp: 0 pixels are PAPER (a 4bpp object with it: not shown) */
#define H8F_LAYER       0x60 /* mode 9: drawn just after layer 0..3 (bits 6..5)               */
#define H8F_HIDE        0x80

/* ---- Limits -------------------------------------------------------------------------------- */
#define H8_OBJ_MAX     128
#define H8_POOL        768  /* band list entries in all (an object: one per band it touches)  */
/* Copper list (6502 RAM, from COPPER): commands of 1-5 bytes; n = low nibble, entry e = (BANK + n) & 255.
 *   00 END  01 lo hi WAIT line  02 n SKIP n lines (0: 256)  03 lo hi JUMP  04 b BANK
 *   1n r g b SET   2n k r g b GRAD (to RGB in k lines, 0: 256; runs by itself)
 *   3n k lo hi TABLE (an RGB triple a line from addr for k lines)
 *   40 o v REG (live register o, line registers only)  41 o lo hi REGW (o, o+1)
 * At most H8_COPPER_MAX commands run a line, the rest on the next lines; at most H8_COPPER_RUNS
 * GRAD/TABLE run at once. Same rules as effects/setup.c and effects/kernel.S. */
#define H8_COPPER_MAX    8  /* commands run a line (a passed WAIT counts; a WAIT/SKIP that waits, END not) */
#define H8_COPPER_RUNS   4

/* ---- Cost model (bench clocks). Part of the specification: objects are dropped by these
 * numbers, never by measured time. Update here and in the firmware together. ------------------ */
#define H8_CONTENTION      50  /* per mille */
#define H8_COST9_LOOP    1300 /* mode 9: the loop and the interrupts of two display lines */
#define H8_COST9_LOOP_SOUND 2430 /* with sound over HDMI: the DVI interrupt makes a data island on every line */
#define H8_BUDGET9OF(loop) ((((16000 - (loop)) * 1000) / (1000 + H8_CONTENTION)) - H8_COST9_ENCODE)
#define H8_BUDGET9       H8_BUDGET9OF(H8_COST9_LOOP)        /* 9900 */
#define H8_BUDGET9_SOUND H8_BUDGET9OF(H8_COST9_LOOP_SOUND)  /* 8823 */
#define H8_COST_COPPER     50  /* copper check, every line */
#define H8_COST_CDUE       50  /* added when the list is due on the line (y >= the WAIT/SKIP line) */
#define H8_COST_CCMD      100  /* a copper command run */
#define H8_COST_CSTART    500  /* added for a GRAD or TABLE started */
#define H8_COST_CRUN      170  /* a GRAD or TABLE running on this line */
#define H8_COST_CLAYER    300  /* mode 9: a layer some of whose registers the copper wrote on this line */
#define H8_COST_CAND       25  /* mode 9: an object listed in the line's band */
/* Mode 8, measured (hires-lab/mode8): the most each part takes. A line of 8000 clocks has 6700 for
 * making it (the DVI interrupt takes 600, the loop 250, and the board is up to 5% slower than the
 * bench); PicoDVI keeps no line in reserve, so no line may take longer. No copper.
 * With sound over HDMI the interrupt takes up to 620 more (589 in the bench), the line that much less. */
#define H8_LIMIT8        6700
#define H8_LIMIT8_SOUND  6080
#define H8_COST8_LINE     285  /* the line's own work */
#define H8_BUDGET8       (H8_LIMIT8 - H8_COST8_LINE)
#define H8_BUDGET8_SOUND (H8_LIMIT8_SOUND - H8_COST8_LINE)
#define H8_COST8_TEXT    4610  /* a line of a text window */
#define H8_COST8_FILL    1420  /* a line of colour 0, where no text is */
#define H8_COST8_CAND      21  /* an object listed in the line's band */
#define H8_COST8_OBJ      200  /* an object on the line: 1bpp transparent, 4bpp */
#define H8_COST8_OBJO     450  /* 1bpp opaque */
#define H8_COST8_C1       126  /* a visible cell of 8 pixels, 1bpp transparent */
#define H8_COST8_C1O       85  /* 1bpp opaque */
#define H8_COST8_C4       188  /* 4bpp */
/* Mode 9, measured (hires-lab/linebuf): the worst a layer takes, so that no line is ever late. */
#define H8_COST9_ENCODE  4100
#define H8_COST9_CLEAR    250  /* BACK, if no opaque layer is on */
/* Layers, by [bpp8 * 2 + tile16] (4bpp 8x8, 4bpp 16x16, 8bpp 8x8, 8bpp 16x16). An opaque one costs
 * the same on every line. A transparent one costs BASE + TILE for each tile of the line that is not
 * tile 0 (of the 40-41 or 20-21 the line shows); they are counted when the line's first map cell
 * is another than on the line before (and on line 0), which costs COUNT [tile16] once more. */
#define H8_COST9_OPAQUE  { 1950, 1550, 750, 520 }
#define H8_COST9_TBASE   { 780, 550, 780, 550 }
#define H8_COST9_TTILE   { 80, 123, 50, 92 }
#define H8_COST9_COUNT   { 450, 250 }
#define H8_COST9_OBJ      205
#define H8_COST9_C1        45
#define H8_COST9_C4        66
#define H8_COST9_C8        53

typedef uint8_t (*H8FontFn)(uint8_t code, int line);

typedef struct {
    int16_t  x, y;
    uint32_t map;
    uint8_t  w, h, flags, colour, paper, set, stride;
    int16_t  c0, c1;            /* first and last visible cell, display order                  */
    uint16_t cost;
} H8Obj;

typedef struct H8State {
    H8FontFn font;
    int      latched, mode, width, height;
    uint16_t regs;
    uint8_t  r[H8_REGS];        /* latched block (mode 9 copper writes change it per frame)     */
    uint8_t  live[H8_REGS];     /* the copy the lines use                                      */
    H8Obj    obj[H8_OBJ_MAX];
    int      nobj;
    uint16_t bandStart[61];     /* band b: pool[bandStart[b] .. bandStart[b+1]-1]              */
    uint8_t  pool[H8_POOL];
    uint8_t  bucketStatus, bucketDropMin;
    uint8_t  pal[256][3];
    uint16_t copper, copperWait, copperBank; /* list pointer, next line it runs, BANK          */
    struct { uint8_t on, e, type, to[3]; uint16_t n, a; uint32_t acc[3], d[3]; } run[H8_COPPER_RUNS];
    uint8_t  status, dropLines, dropMin, frame;
    uint32_t countKey[H8_LAYERS];int countN[H8_LAYERS], count[H8_LAYERS];  /* mode 9: tiles counted */
    int      cursorCol, cursorRow;  /* mode 8 console cursor (set by the caller), -1 none     */
    int      hdmiSound;         /* set by the caller: 1 = the board sends sound over HDMI     */
    int      frameBudget;       /* a line's budget in this frame (h8FrameStart, by hdmiSound)  */
    int      lastDrawn, lastDropped, lastBudget, lastUsed, lastCopper;   /* for tests */
} H8State;

void h8Init(H8State *s, H8FontFn font);
void h8FrameStart(H8State *s, const H8Mem *m, uint16_t regs, const uint8_t pal[256][3]);
void h8Line(H8State *s, const H8Mem *m, int y, uint8_t *rgb, uint8_t *idx);   /* idx may be NULL */

uint8_t  h8Far(const H8Mem *m, uint32_t far);
uint32_t h8FarAdd(uint32_t far, int32_t offset);   /* bank 0 wraps at 16 bits */

#endif
