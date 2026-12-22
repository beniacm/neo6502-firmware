// ***************************************************************************************
//
//      lay8.c: mode 8 on core 1. LAY8Frame in the vertical blank latches what the 6502
//      set up (the registers and object table of mode 9) and makes the tables of the
//      frame; LAY8Line makes a line of 640 pixels: the text of the window the line is
//      in (text/text_kernel.S, straight into the three lanes), then the objects over
//      it (lay8_kernel.S).
//
//      A line has 8000 clocks and PicoDVI keeps none in reserve, so what a line may
//      cost is counted beforehand: L8C_* are the most each part takes in the bench
//      (hires-lab/mode8/test.py checks every line against them). They are part of the
//      rules: the reference renderer has the same numbers (layer_ref.h, H8_COST8_*).
//
//      While sound goes over HDMI the DVI interrupt makes a data island on every line
//      (hdmi/: 620 clocks more at most), and a line may take that much less: LAY8Frame
//      is told, and the frame's lines have the lower limit (6080 for 6700).
//
//      Memory: the work area lies over mode 7's tables and mode 9's work area, the
//      objects where the sprites are. The last LAY8_RESERVED bytes of the display
//      memory, which is not shown, hold the two windows' colour tables (16 KB each,
//      the last one where mode 7 has its own) and their fonts as the text kernel wants
//      them (2 KB each).
//
// ***************************************************************************************

#include "lay8.h"
#include "../text/text.h"

#ifdef LAY_BENCH                                                                // hires-lab/mode8/test.py
#define RAMFUNC
#define RAMDATA
void GFXGetPalette(uint8_t colour,uint8_t *r,uint8_t *g,uint8_t *b);
#else
#include "pico.h"
#define RAMFUNC __attribute__((noinline,section(".scratch_x.lay8")))            // (main RAM is short of room)
#define RAMDATA __attribute__((section(".scratch_x.lay8data")))                 // Read while a line is made
void LAYGetPalette(uint8_t colour,uint8_t *rgb);
#endif
#ifdef LAY_BENCH
extern uint8_t cpuMemory[],gfxObjectMemory[],graphicsMemory[];
#else
#include "interface/memory.h"                                                   // (gfxObjectMemory is in graphicsMemory)
#endif
extern uint32_t layFaults;                                                      // (lay_kernel.S)

#define L8C_LIMIT       6700                                                    // Clocks: all a line may take,
#define L8C_LIMIT_SOUND 6080                                                    // with sound over HDMI,
#define L8C_LINE        285                                                     // of which LAY8Line itself,
#define L8C_TEXT        4610                                                    // a line of text, or of colour 0
#define L8C_FILL        1420                                                    // where no text is,
#define L8C_BUDGET(limit) ((limit) - L8C_LINE)
#define L8C_CAND        21                                                      // an object in the band of 8 lines,
#define L8C_OBJ         200                                                     // one on the line (an opaque one
#define L8C_OBJO        450                                                     // has two ends to fit in),
static const uint8_t RAMDATA cellCost[3] = { 126,85,188 };                      // and its cells of 8 pixels: 1bpp,
																				// 1bpp opaque, 4bpp
#define RD16(p,o) ((p)[o] | ((p)[(o)+1] << 8))
#define MEMORYSIZE      76800                                                   // of the display memory

static lay8_work *W;
static m8_obj *O;
static const uint8_t *layFont,*layReverse;
static uint16_t regsNow;                                                        // 0: nothing latched yet
static uint8_t  status,bucketStatus,dropMin,bucketDropMin,dropLines,frame;
static uint32_t faultsSeen;
static int32_t  lineBudget = L8C_BUDGET(L8C_LIMIT);                             // of this frame's lines (in RAM)

// ***************************************************************************************
//
//      Memory: a far address is bank * 64K + address: 6502 memory, graphics RAM, video
//      RAM (2 banks). What lies outside is replaced by something harmless.
//
// ***************************************************************************************

static const uint8_t *RAMFUNC _far(uint32_t a) {
	uint32_t o = a & 0xFFFF,bank = (a >> 16) & 15;
	if (bank == 1 && o < 0x8000) return gfxObjectMemory + o;
	if (bank == 2 || (bank == 3 && o < MEMORYSIZE-65536)) return graphicsMemory + (bank - 2) * 65536 + o;
	return cpuMemory + o;
}

static inline uint32_t _rd24(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16); }

//
//      Where a row of a text is: a far address and bytes on from it. In 6502 memory
//      that wraps at 64K. The 80 bytes are then read straight on.
//
static const uint8_t *RAMFUNC _row(uint32_t a,int32_t offset) {
	if ((a >> 16) == 0) return cpuMemory + ((a + offset) & 0xFFFF);
	return _far((a + offset) & 0xFFFFF);
}

// ***************************************************************************************
//
//      The objects, at a flip: clipped in x, where they are in the groups of 8 pixels
//      the kernel draws, and listed by bands of 8 lines in table order (a counting
//      sort into one pool). Objects of 8 bits a pixel and opaque ones of 4 are not
//      for this mode.
//
// ***************************************************************************************

static void _objects(void) {
	const uint8_t *r = W->regs;
	uint16_t tab = RD16(r,8);
	int count = r[10],used = 0;
	uint16_t *start = W->start;
	bucketStatus = 0;bucketDropMin = 0xFF;
	if (count > LAY8_OBJECTS) { count = LAY8_OBJECTS;bucketStatus = 4; }
	for (int b = 0;b < LAY8_BANDS+2;b++) start[b] = 0;
	for (int i = 0;i < count;i++) {
		uint8_t e[16];
		m8_obj *o = &O[i];
		for (int k = 0;k < 16;k++) e[k] = cpuMemory[(uint16_t)(tab + 16*i + k)];
		int x = (int16_t)RD16(e,0),y = (int16_t)RD16(e,2),w = e[7],h8 = 8 * e[8],f = e[9],depth = f & 3;
		o->h8 = 0;
		int c0 = x < 0 ? (-x) >> 3 : 0,c1 = x > 639 ? -1 : (639 - x) >> 3;      // Cells with a pixel to be seen
		if (c1 > w - 1) c1 = w - 1;
		if (c1 < c0 || h8 == 0 || (f & 0x80) || depth > 1 || (depth == 1 && (f & 0x10)) ||
															(e[12] == 0xFF && depth != 0)) continue;
		int bottom = y + h8 - 1;
		if (bottom < 0 || y > 479) continue;
		int first = y < 0 ? 0 : y >> 3,last = bottom > 479 ? LAY8_BANDS-1 : bottom >> 3;
		if (used + last - first + 1 > LAY8_POOL) {                              // Pool full: left out
			bucketStatus |= 2;
			if (bucketDropMin == 0xFF) bucketDropMin = i;
			continue;
		}
		used += last - first + 1;
		for (int b = first;b <= last;b++) start[b+2]++;
		int flipx = (f >> 2) & 1,opaque = (f >> 4) & 1,n = c1 - c0 + 1;
		int dx = x + 8 * c0;                                                    // -7 .. 639
		int s = dx & 7,q = dx >> 3,g = n + (s != 0);                            // Groups q .. q+g-1 of 8 pixels
		int kind = (depth ? K8_4BPP : opaque ? K8_OPAQUE : 0) | (flipx ? K8_FLIPX : 0) | ((f & 8) ? K8_FLIPY : 0);
		o->skip = 0;
		if (q < 0) { o->skip = 1;g--;q = 0; } else kind |= K8_FIRST;            // The first is left of the screen
		if (q + g > 80) g = 80 - q; else if (s != 0) kind |= K8_LAST;           // The last is right of it
		o->y = y;o->h8 = h8;
		o->cells = _far(_rd24(e+4)) + (flipx ? w - 1 - c0 : c0);
		o->set = e[12] == 0xFF ? layFont : _far(e[12] << 11);
		o->n = n;o->kind = kind;o->s = s;o->lane = 16 * q;o->g = g;
		o->stride = e[13] ? e[13] : w;
		o->colour = e[10];o->paper = e[11];
		o->cost = (!depth && opaque ? L8C_OBJO : L8C_OBJ) + n * cellCost[depth ? 2 : opaque];
	}
	for (int b = 2;b < LAY8_BANDS+2;b++) start[b] += start[b-1];                // start[b+1]: where band b begins,
	for (int i = 0;i < count;i++) {                                             // moved up as it fills
		m8_obj *o = &O[i];
		if (o->h8 == 0) continue;
		int bottom = o->y + o->h8 - 1;
		int first = o->y < 0 ? 0 : o->y >> 3,last = bottom > 479 ? LAY8_BANDS-1 : bottom >> 3;
		for (int b = first;b <= last;b++) W->pool[start[b+1]++] = i;
	}
}                                                                               // Now band b is start[b]..start[b+1]-1

// ***************************************************************************************
//
//      Colours: the palette, and for each colour the symbols of its blue, green and
//      red, each DC balanced by itself (the text kernel's levels), for the objects.
//      16 more entries are the first 16 again: a 4bpp object is COLOUR + 0..15.
//
// ***************************************************************************************

static void _palette(void) {
	uint32_t a = _rd24(W->regs + 14);
	if ((a >> 16) == 0xFF) {                                                    // The firmware's
		for (int c = 0;c < 256;c++) {
#ifdef LAY_BENCH
			GFXGetPalette(c,&W->rgb[c][0],&W->rgb[c][1],&W->rgb[c][2]);
#else
			LAYGetPalette(c,W->rgb[c]);
#endif
		}
	} else {                                                                    // 256 red, 256 green, 256 blue
		const uint8_t *p = _far(a);
		for (int c = 0;c < 256;c++) {
			W->rgb[c][0] = p[c];W->rgb[c][1] = p[c+256];W->rgb[c][2] = p[c+512];
		}
	}
	for (int c = 0;c < 272;c++) {
		uint32_t *t = colourTable + 4 * c;
		const uint8_t *rgb = W->rgb[c & 255];
		t[0] = text_zsym[rgb[2]];t[1] = text_zsym[rgb[1]];t[2] = text_zsym[rgb[0]];
	}
	for (int k = 0;k < 3;k++) W->back[k] = colourTable[k] * 0x401;              // Colour 0, both pixels of a word
}

// ***************************************************************************************
//
//      The two text windows: layer 0, and layer 1 from line SPLIT on. Each has its
//      characters, colour bytes, font and 16 colours from BASE; a font becomes 8 rows
//      of 256 bytes with bit 0 the left pixel, the colours a table of the words of
//      every ink and paper. The second window makes its own only where it differs.
//
// ***************************************************************************************

static void _font(uint8_t *to,int set) {
	const uint8_t *from = set == 0xFF ? layFont : _far(set << 11);
	for (int c = 0;c < 256;c++) {
		for (int l = 0;l < 8;l++) to[l * 256 + c] = layReverse[from[c * 8 + l]];
	}
}

static void _colours(uint32_t *ct,int base) {
	uint8_t rgb[16][3];
	uint16_t sym[3][16];
	for (int i = 0;i < 16;i++) {
		const uint8_t *c = W->rgb[(base + i) & 255];
		rgb[i][0] = c[0];rgb[i][1] = c[1];rgb[i][2] = c[2];
	}
	text_palette_syms(sym,rgb);
	text_build_table(ct,sym);
}

static void _windows(void) {
	uint8_t *top = graphicsMemory + MEMORYSIZE;
	int split = RD16(W->regs,19);
	for (int k = 0;k < 2;k++) {
		const uint8_t *r = W->regs + 32 + 16 * k;
		lay8_window *t = &W->window[k];
		uint8_t *font = top - 34816 - 2048 * k;
		uint32_t *ct = (uint32_t *)(top - 16384 - 16384 * k);
		t->on = (r[0] == 2);
		if (!t->on) continue;
		t->map = _rd24(r+2) & 0xFFFFF;t->aux = _rd24(r+12) & 0xFFFFF;
		t->stride = r[7] ? r[7] : 80;
		t->base = r[6];
		t->offset = (int16_t)RD16(r,10) - (k ? split : 0);
		if (k == 1 && W->window[0].on && r[5] == W->regs[32+5]) font = (uint8_t *)W->window[0].font;
		else _font(font,r[5]);
		if (k == 1 && W->window[0].on && t->base == W->window[0].base) ct = (uint32_t *)W->window[0].ct;
		else _colours(ct,t->base);
		t->font = font;t->ct = ct;
	}
	W->split = (W->window[1].on && split < 480) ? split : 480;
	for (int i = 0;i < 80;i++) W->plain[i] = 0x0F;
}

// ***************************************************************************************
//
//      Mode 8 begins: where to work, the firmware's characters (8 bytes each), a table
//      of bytes with their bits reversed, and 81 words for the kernel.
//
// ***************************************************************************************

void LAY8Start(lay8_work *work,m8_obj *objects,const uint8_t *font,const uint8_t *reverse,uint32_t *buffer) {
	W = work;O = objects;layFont = font;layReverse = reverse;regsNow = 0;
	W->ctx.obj = O;W->ctx.colours = colourTable;W->ctx.buf = buffer;W->ctx.rev = reverse;
	faultsSeen = layFaults;
}

// ***************************************************************************************
//
//      In the vertical blank: report on the frame shown, take over the registers and
//      objects if the program says so (FLIP), then the colours and the windows.
//      hdmiSound: sound goes over HDMI while this frame is sent.
//
// ***************************************************************************************

void LAY8Frame(uint16_t regs,int hdmiSound) {
	#define REG(o) cpuMemory[(uint16_t)(regs + (o))]
	lineBudget = L8C_BUDGET(hdmiSound ? L8C_LIMIT_SOUND : L8C_LIMIT);
	if (regs != regsNow) regsNow = 0;
	if (regsNow != 0) {
		if (layFaults != faultsSeen) status |= 16;                              // It read where no memory is
		REG(2) = status;REG(3) = dropLines;REG(4) = dropMin;
	}
	faultsSeen = layFaults;
	REG(5) = ++frame;
	uint8_t flip = REG(1);
	if (regsNow == 0 || flip != 0) {
		for (int i = 0;i < 96;i++) W->regs[i] = REG(i);
		if (flip < 0x80) REG(1) = 0;
		regsNow = regs;
		_objects();
	}
	_palette();
	_windows();
	status = bucketStatus;dropMin = bucketDropMin;dropLines = 0;
}

// ***************************************************************************************
//
//      A line: the text, then the objects that fit in its time by the costs above,
//      in table order; the first that does not fit and all after it are left out.
//
// ***************************************************************************************

void RAMFUNC LAY8Line(int y,uint32_t *tmds) {
	lay8_work *w = W;
	int budget = lineBudget;
	const lay8_window *t = &w->window[y >= w->split];

	if (t->on) {                                                                // The text
		int v = y + t->offset;
		int32_t row = (v >> 3) * t->stride;
		text_line(tmds,_row(t->map,row),t->aux != 0 ? _row(t->aux,row) : w->plain,t->font + ((v & 7) << 8),t->ct);
		budget -= L8C_TEXT;
	} else {
		m8_fill(tmds,w->back);
		budget -= L8C_FILL;
	}

	uint8_t *idx = w->accepted + LAY8_OBJECTS;                                  // The objects that fit; stored from
	const uint8_t *p = w->pool + w->start[y >> 3],*end = w->pool + w->start[(y >> 3) + 1];	// the end: object 0 is
	budget -= L8C_CAND * (end - p);                                             // drawn last
	while (p != end) {
		int i = *p++;
		const m8_obj *o = &O[i];
		if ((uint32_t)(y - o->y) >= o->h8) continue;
		budget -= o->cost;
		if (budget < 0) {                                                       // This one and all after it are not
			if (i < dropMin) dropMin = i;                                       // drawn on this line
			status |= 1;
			if (dropLines != 255) dropLines++;
			break;
		}
		*--idx = i;
	}
	if (idx != w->accepted + LAY8_OBJECTS) {
		w->ctx.line = tmds;w->ctx.y = y;
		m8_objects(&w->ctx,idx,w->accepted + LAY8_OBJECTS);
	}
}
