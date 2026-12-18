// ***************************************************************************************
//
//      layers.h: the layer modes on core 1 (mode 9: 320 x 240, 256 colours, up to 4 tile
//      layers and objects, copper). Shared by C and the assembler files.
//
//      What the registers mean is in common/../docs and in the reference renderer, which
//      the emulator uses (emulator/src/core/layer_ref.cpp); this must draw the same.
//
// ***************************************************************************************

#ifndef LAYERS_H
#define LAYERS_H

// ---- copper state (struct fx_copper)
#define CU_PAL      0       // uint32_t *  256 entries x 16 bytes {B, G, R, the pair word of level n}
#define CU_MEM      4       // uint8_t *   6502 memory (64 KB, addresses wrap at 16 bits)
#define CU_LUT      8       // uint32_t *  level -> pair word, 16 bytes apart (CU_PAL's 4th words)
#define CU_WAIT     12      // uint32_t    first line at which commands run again (0xffff: none)
#define CU_ACTIVE   16      // uint32_t    bit n: slot n runs
#define CU_PC       20      // uint32_t    6502 address of the next command
#define CU_RGB      24      // uint8_t (*)[3]  the live palette RGB (read and written)
#define CU_LIVE     28      // uint8_t *  the live register block (96 bytes)
#define CU_REGMASK  32      // const uint32_t * 96 bit mask: offsets REG may write
#define CU_BANK     36      // uint32_t  BANK
#define CU_DIRTY    40      // uint32_t  bit n: registers 16n..16n+15 were written
#define CU_RAN      44      // uint32_t  commands run on this line
#define CU_STARTS   48      // uint32_t  of these GRAD and TABLE
#define CU_SLOT     52      // 4 slots of 32 bytes
#define CU_SLOTS    4
#define SL_ACCB     0       // GRAD: 8.24 level accumulators and signed steps
#define SL_DB       4       // TABLE: SL_ACCB holds the 6502 address of the next triple
#define SL_ACCG     8
#define SL_DG       12
#define SL_ACCR     16
#define SL_DR       20
#define SL_COUNT    24      // uint16 lines left
#define SL_ENTRY    26      // uint8
#define SL_TYPE     27      // 0 GRAD, 1 TABLE
#define SL_TGT      28      // GRAD target R, G, B
#define CU_CMDS     8       // commands run a line at most; the rest on the next lines

#ifndef __ASSEMBLER__
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { uint32_t acc_b, d_b, acc_g, d_g, acc_r, d_r; uint16_t count; uint8_t entry, type, tgt[4]; } fx_slot;
typedef struct fx_copper {
	uint32_t *pal; const uint8_t *mem; const uint32_t *lut;
	uint32_t wait, active, pc;
	uint8_t (*rgb)[3]; uint8_t *live; const uint32_t *regmask; uint32_t bank;
	uint32_t dirty, ran, starts;
	fx_slot slot[CU_SLOTS];
} fx_copper;                                                                    // 180 bytes

typedef struct {                                                                // A tile layer made ready, 52 bytes
	uint32_t h;                                                                 // (lay_kernel.S, lb_layer_entries)
	int32_t sx;
	const int16_t *tabx;
	uint32_t wmask;
	int32_t sy;
	uint32_t hmask;
	const uint16_t *map;
	uint32_t wl, lw;
	const uint8_t *set;
	uint32_t rowbytes, opq, base;
} lay_layer;

typedef struct {                                                                // An object as latched, clipped in x
	int16_t y;uint16_t h8;                                                      // 8 * H, 0: not shown
	uint32_t h;                                                                 // Its kernel
	int16_t dx;uint8_t n,colour;                                                // X of the first cell drawn, cells
	const uint8_t *cells;                                                       // Its glyph number in the first row
	const uint8_t *set;
	uint8_t gl,stride;                                                          // Bytes a glyph line, a map row
	uint16_t cost;                                                              // Bits 0-11; 12,13 layer; 15 flip Y
} lay_obj;                                                                      // 24 bytes (lay_kernel.S)

#define LAY_OBJECTS     128
#define LAY_POOL        768                                                     // Objects in bands of 8 lines, in all
#define LAY_BANDS       30
#define LAY_LIST        212                                                     // Words of drawing list
#define LAY_MARGIN      36                                                      // Bytes around the line drawn
#define LAY_LINE        408

typedef struct {                                                                // Main work area, 3072 bytes; lies
	uint8_t  rgb[256][3];                                                       // over tables of mode 7
	uint8_t  pool[LAY_POOL];
	uint8_t  latched[96],live[96];
	uint16_t start[LAY_BANDS+2];
	fx_copper copper;
	lay_layer layer[4];
	uint32_t list[LAY_LIST];
} lay_work;

extern uint32_t colourTable[];                                                  // Colour -> blue, green, red words
extern const uint32_t tmdsPair[256];                                            // Level -> a word of two pixels

// hooks: the work areas (owned by others in other modes)
void LAYStart(lay_work *work,lay_obj *objects,const uint8_t *font);             // A layer mode begins
void LAYFrame(uint16_t regs,int hdmiSound);                                     // In the vertical blank (hdmiSound:
                                                                                // sound over HDMI is on, lines have less)
void LAYLine(int y,uint32_t *tmds);                                             // Line 0..239

// kernels
void lb_run(const uint32_t *list);
uint32_t *lb_layer_entries(uint32_t *e,const lay_layer *p,int y,uint8_t *view);
uint32_t *lb_obj_entries(uint32_t *e,const lay_obj *o,const uint8_t *idx,int n,int y,uint8_t *view);
void fx_copper_full(fx_copper *c,uint32_t y);
void fx_copper_cmd(fx_copper *c,uint32_t y);
extern uint32_t layFaults;

#ifdef __cplusplus
}
#endif
#endif
#endif
