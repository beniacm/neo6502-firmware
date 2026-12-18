// ***************************************************************************************
//
//      lay8.h: mode 8 on core 1 (640 x 480: an 80 column text layer in two windows and
//      objects drawn over the finished line). Shared by C and the assembler file.
//
//      The registers, the object table and the rules are mode 9's (layers.h); what the
//      reference renderer (emulator/src/core/layer_ref.cpp) draws, this must draw.
//
// ***************************************************************************************

#ifndef LAY8_H
#define LAY8_H

// ---- an object as latched (m8_obj, 24 bytes)
#define O8_Y        0       // int16_t   first line
#define O8_H8       2       // uint16_t  lines, 0: not shown
#define O8_CELLS    4       // uint8_t * the first row's glyph number of the cell drawn first
#define O8_SET      8       // uint8_t * the glyph set
#define O8_N        12      // uint8_t   cells drawn, 1..80
#define O8_KIND     13      // uint8_t   K8_*
#define O8_S        14      // uint8_t   pixels the first cell begins after a multiple of 8 (0..7)
#define O8_SKIP     15      // uint8_t   1: its first group of 8 pixels is left of the screen
#define O8_LANE     16      // uint16_t  16 * the first group shown (0..79)
#define O8_G        18      // uint8_t   groups shown, 1..80
#define O8_STRIDE   19      // uint8_t   map bytes a row
#define O8_COLOUR   20      // uint8_t
#define O8_PAPER    21      // uint8_t
#define O8_COST     22      // uint16_t  clocks, by the cost rule
#define O8_SIZE     24

#define K8_OPAQUE   0x01    // 1bpp: 0 bits are PAPER
#define K8_4BPP     0x02    // 4 bits a pixel, else 1
#define K8_FLIPX    0x04
#define K8_FLIPY    0x08
#define K8_FIRST    0x10    // opaque: the first group shown is the one the object begins in
#define K8_LAST     0x20    // opaque: the last group shown is the one it ends in

// ---- what m8_objects is given (m8_ctx)
#define CX_LINE     0       // uint32_t * the line: 3 lanes of 320 words, blue first
#define CX_Y        4       // int        its number
#define CX_OBJ      8       // m8_obj *   the objects
#define CX_COLOURS  12      // uint32_t * colour -> {blue, green, red symbol, -}, 272 entries
#define CX_BUF      16      // uint32_t * 81 words to work in
#define CX_REV      20      // uint8_t *  byte -> its bits in reverse order

#ifndef __ASSEMBLER__
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	int16_t y;uint16_t h8;
	const uint8_t *cells,*set;
	uint8_t n,kind,s,skip;
	uint16_t lane;uint8_t g,stride;
	uint8_t colour,paper;uint16_t cost;
} m8_obj;

typedef struct {
	uint32_t *line;int y;
	const m8_obj *obj;const uint32_t *colours;
	uint32_t *buf;const uint8_t *rev;
} m8_ctx;

typedef struct {                                                                // A text window made ready
	uint32_t map,aux;                                                           // Far addresses; aux 0: no colours
	const uint8_t *font;                                                        // 8 rows of 256 bytes, bit 0 left
	const uint32_t *ct;                                                         // Its colours' table (16 KB)
	int32_t offset;                                                             // Line of the text = y + this
	uint16_t stride;uint8_t on,base;
} lay8_window;

#define LAY8_OBJECTS    128
#define LAY8_POOL       768                                                     // Objects in bands of 8 lines, in all
#define LAY8_BANDS      60
#define LAY8_RESERVED   36864                                                   // The end of the display memory:
																				// 2 fonts of 2 KB, 2 tables of 16 KB
typedef struct {                                                                // Main work area; lies over tables
	lay8_window window[2];                                                      // of mode 7 (and mode 9's area).
	uint16_t split,spare;                                                       // What a line needs comes first:
	uint32_t back[3];                                                           // colour 0, where no text is
	m8_ctx   ctx;
	uint16_t start[LAY8_BANDS+2];
	uint8_t  plain[80];                                                         // Colour bytes of a text without
	uint8_t  accepted[LAY8_OBJECTS];                                            // Objects drawn on the line
	uint8_t  regs[96];                                                          // As latched
	uint8_t  pool[LAY8_POOL];
	uint8_t  rgb[256][3];
} lay8_work;

extern uint32_t colourTable[];                                                  // (mode 8: 272 entries used)

// hooks: the work areas (owned by others in other modes)
void LAY8Start(lay8_work *work,m8_obj *objects,const uint8_t *font,const uint8_t *reverse,uint32_t *buffer);
void LAY8Frame(uint16_t regs,int hdmiSound);                                    // In the vertical blank (hdmiSound:
                                                                                // sound over HDMI is on, lines have less)
void LAY8Line(int y,uint32_t *tmds);                                            // Line 0..479

// kernels (lay8_kernel.S)
void m8_objects(const m8_ctx *c,const uint8_t *idx,const uint8_t *end);
void m8_fill(uint32_t *line,const uint32_t *bgr);

#ifdef __cplusplus
}
#endif
#endif
#endif
