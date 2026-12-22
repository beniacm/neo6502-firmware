// ***************************************************************************************
//
//      layers.c: mode 9 on core 1. LAYFrame in the vertical blank latches what the 6502
//      set up, LAYLine makes a line: the copper, the layers and objects drawn back to
//      front into a line of colour numbers (lay_kernel.S), and that through the colour
//      table into the three lanes (tmds_line_lut.S).
//
//      The rules are those of the reference renderer the emulator uses; the constants
//      LAYC_* are part of them and must be the same there (layer_ref.h, H8_COST9_*).
//
//      While sound goes over HDMI the DVI interrupt makes a data island on every line
//      (hdmi/), and the two lines of a picture line have that much less: LAYFrame is
//      told, and the frame's lines have the smaller budget (8823 for 9900).
//
// ***************************************************************************************

#include "layers.h"

#ifdef LAY_BENCH                                                                // hires-lab/mode9/test.py
#define RAMFUNC
extern uint8_t cpuMemory[],gfxObjectMemory[],graphicsMemory[];
void GFXGetPalette(uint8_t colour,uint8_t *r,uint8_t *g,uint8_t *b);
#else
#include "pico.h"
#include <stdint.h>
#include "interface/memory.h"                                                   // (gfxObjectMemory is in graphicsMemory)
#define RAMFUNC __attribute__((noinline,section(".time_critical.layers")))
void LAYGetPalette(uint8_t colour,uint8_t *rgb);
#endif
void line_lut320(uint32_t *out,const uint8_t *src,const uint32_t *tab);

#define LAYC_LOOP       1300                                                    // Clocks: the loop and interrupts,
#define LAYC_LOOP_SOUND 2430                                                    // with sound over HDMI,
#define LAYC_ENCODE     4100                                                    // the colour table encoder
#define LAYC_BUDGET(loop) (((16000 - (loop)) * 1000) / 1050 - LAYC_ENCODE)      // 9900, with sound 8823
#define LAYC_CLEAR      250                                                     // BACK, if no opaque layer is on
#define LAYC_COPPER     50                                                      // the copper: always, a line it has
#define LAYC_CDUE       50                                                      // work, a command, GRAD and TABLE
#define LAYC_CCMD       100                                                     // more to start, one that runs, a
#define LAYC_CSTART     500                                                     // layer whose registers it wrote
#define LAYC_CRUN       170
#define LAYC_CLAYER     300
#define LAYC_CAND       25                                                      // an object in the band of 8 lines
#define LAYC_OBJ        205                                                     // and one on the line,
																				// and its cells of 8 pixels
#define RAMDATA __attribute__((section(".time_critical.laydata")))              // Read while a line is made
static const uint8_t  RAMDATA cellCost[3] = { 45,66,53 };                               // 1, 4, 8 bits a pixel
																				// Layers of 4bpp 8x8, 4bpp 16x16, 8bpp
static const uint16_t RAMDATA opaqueCost[4] = { 1950,1550,750,520 };            // 8x8, 8bpp 16x16 tiles: opaque;
static const uint16_t RAMDATA baseCost[4] = { 780,550,780,550 };                // transparent, and for each tile of
static const uint8_t  RAMDATA tileCost[4] = { 80,123,50,92 };                   // the line that is not tile 0;
static const uint16_t RAMDATA countCost[2] = { 450,250 };                       // counting those (8x8, 16x16)

extern void lb_to16(void),lb_to8(void),lb_tt16(void),lb_tt8(void);
extern void lb_to16_4(void),lb_to8_4(void),lb_tt16_4(void),lb_tt8_4(void);
extern void lb_oc8(void),lb_oc8f(void),lb_oc4(void),lb_oc4f(void),lb_oc1(void),lb_oc1f(void);
extern void lb_fill(void),lb_end(void);
typedef void (*kernel)(void);
static const kernel RAMDATA layerKernel[8] = {
	lb_to8_4,lb_to16_4,lb_to8,lb_to16,lb_tt8_4,lb_tt16_4,lb_tt8,lb_tt16 };
static const kernel objectKernel[6] = { lb_oc1,lb_oc1f,lb_oc4,lb_oc4f,lb_oc8,lb_oc8f };

#define H(f) ((uint32_t)(uintptr_t)(f))
#define RD16(p,o) ((p)[o] | ((p)[(o)+1] << 8))

static lay_work *W;
static lay_obj  *O;
static const uint8_t *layFont;
uint8_t layLineBuffer[LAY_LINE] __attribute__((aligned(4)));                   // (the mouse cursor's line otherwise)
#define lineBuffer layLineBuffer
static uint8_t  accepted[LAY_OBJECTS];                                          // Objects drawn on the line
static uint16_t regsNow;                                                        // 0: nothing latched yet
static uint8_t  status,bucketStatus,dropMin,bucketDropMin,dropLines,frame;
static uint8_t  layersOn;                                                       // Bit n: draw layer n
static int8_t   firstLayer;                                                     // The opaque one drawn first, or -1
static uint16_t cost[4];                                                        // of the layers
static uint8_t  kind[4];                                                        // +4: transparent
static struct { const uint16_t *cell;uint16_t n,tiles; } counted[4];            // Tiles counted: where, how many
static uint32_t faultsSeen;
static int32_t  lineBudget = LAYC_BUDGET(LAYC_LOOP);                            // of this frame's lines (in RAM)

static const uint32_t RAMDATA regmask9[3] = { 1u << 11,0xFFFFFFFF,0xFFFFFFFF };         // BACK and every layer byte

// ***************************************************************************************
//
//      Memory: a far address is bank * 64K + address: 6502 memory, graphics RAM, video
//      RAM (2 banks). What lies outside is replaced by something harmless.
//
// ***************************************************************************************

static const uint8_t *RAMFUNC _far(uint32_t a) {
	uint32_t o = a & 0xFFFF,bank = (a >> 16) & 15;
	if (bank == 1 && o < 0x8000) return gfxObjectMemory + o;
	if (bank == 2 || (bank == 3 && o < 76800-65536)) return graphicsMemory + (bank - 2) * 65536 + o;
	return cpuMemory + o;
}

static inline uint32_t _rd24(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16); }

// ***************************************************************************************
//
//      A layer's registers (the live ones) made ready, and which layers there are.
//      Nothing under the last opaque layer can be seen: that one is drawn first.
//
// ***************************************************************************************

static void RAMFUNC _prepareLayer(int l) {
	const uint8_t *r = W->live + 32 + 16 * l;
	lay_layer *p = &W->layer[l];
	int f = r[1],t16 = (f >> 1) & 1,bpp8 = (f >> 2) & 1,transparent = f & 1;
	int lw = 3 + t16,wl = r[7] & 15;
	if (wl < 6 - t16) wl = 6 - t16;                                             // At least 512 pixels wide
	int k = transparent * 4 + bpp8 * 2 + t16;
	p->h = H(layerKernel[k]);
	p->sx = (int16_t)RD16(r,8);p->sy = (int16_t)RD16(r,10);
	p->tabx = (f & 8) ? (const int16_t *)_far(_rd24(r+12) & 0xFFFFFE) : 0;
	p->wmask = (1u << (lw + wl)) - 1;p->hmask = (1u << (lw + (r[7] >> 4))) - 1;
	p->map = (const uint16_t *)_far(_rd24(r+2) & 0xFFFFFE);
	p->wl = wl;p->lw = lw;
	p->set = _far(r[5] << 11);
	p->rowbytes = (bpp8 ? 8 : 4) << t16;
	p->opq = transparent ? (r[15] ? r[15] : 1024) : 0;
	p->base = bpp8 ? 0 : r[6] & 0xF0;
	kind[l] = k;
	cost[l] = opaqueCost[k & 3];
	counted[l].cell = 0;
}

// ***************************************************************************************
//
//      What a transparent layer costs on line y: by the tiles there are on the line,
//      counted when the line's first map cell is not the one of the line before.
//
// ***************************************************************************************

static int RAMFUNC _countTiles(const uint16_t *p,int n) {
	int c = 0;
	do { if (*p++ & 1023) c++; } while (--n != 0);
	return c;
}

static int RAMFUNC _transparentCost(int l,int y) {
	const lay_layer *p = &W->layer[l];
	int k = kind[l] & 3,sx = p->sx,c = baseCost[k];
	if (p->tabx) sx += p->tabx[y];
	sx &= p->wmask;
	int col = sx >> p->lw,n = ((sx & ((1 << p->lw) - 1)) + 319 + (1 << p->lw)) >> p->lw;
	const uint16_t *row = p->map + ((((p->sy + y) & p->hmask) >> p->lw) << p->wl);
	if (row + col != counted[l].cell || n != counted[l].n) {
		int before = (1 << p->wl) - col;                                        // Up to where the map wraps
		counted[l].cell = row + col;counted[l].n = n;
		counted[l].tiles = n <= before ? _countTiles(row + col,n)
									   : _countTiles(row + col,before) + _countTiles(row,n - before);
		c += countCost[k & 1];
	}
	return c + tileCost[k] * counted[l].tiles;
}

static void RAMFUNC _whichLayers(void) {
	int on = 0,first = -1;
	for (int l = 0;l < 4;l++) {
		const uint8_t *r = W->live + 32 + 16 * l;
		if (r[0] == 1) {
			on |= 1 << l;
			if (!(r[1] & 1)) first = l;
		}
	}
	if (first > 0) on &= ~((1 << first) - 1);
	layersOn = on;firstLayer = first;
}

// ***************************************************************************************
//
//      The objects, at a flip: clipped in x, and listed by bands of 8 lines in table
//      order (a counting sort into one pool).
//
// ***************************************************************************************

static void _objects(void) {
	const uint8_t *r = W->latched;
	uint16_t tab = RD16(r,8);
	int count = r[10],used = 0;
	uint16_t *start = W->start;
	bucketStatus = 0;bucketDropMin = 0xFF;
	if (count > LAY_OBJECTS) { count = LAY_OBJECTS;bucketStatus = 4; }
	for (int b = 0;b < LAY_BANDS+2;b++) start[b] = 0;
	for (int i = 0;i < count;i++) {
		uint8_t e[16];
		lay_obj *o = &O[i];
		for (int k = 0;k < 16;k++) e[k] = cpuMemory[(uint16_t)(tab + 16*i + k)];
		int x = (int16_t)RD16(e,0),y = (int16_t)RD16(e,2),w = e[7],h8 = 8 * e[8],f = e[9],depth = f & 3;
		o->h8 = 0;
		int c0 = x < 0 ? (-x) >> 3 : 0,c1 = x > 319 ? -1 : (319 - x) >> 3;      // Cells with a pixel to be seen
		if (c1 > w - 1) c1 = w - 1;
		if (c1 < c0 || h8 == 0 || (f & 0x80) || depth == 3 || (e[12] == 0xFF && depth != 0)) continue;
		int bottom = y + h8 - 1;
		if (bottom < 0 || y > 239) continue;
		int first = y < 0 ? 0 : y >> 3,last = bottom > 239 ? LAY_BANDS-1 : bottom >> 3;
		if (used + last - first + 1 > LAY_POOL) {                               // Pool full: left out
			bucketStatus |= 2;
			if (bucketDropMin == 0xFF) bucketDropMin = i;
			continue;
		}
		used += last - first + 1;
		for (int b = first;b <= last;b++) start[b+2]++;
		int flipx = (f >> 2) & 1;
		o->y = y;o->h8 = h8;
		o->h = H(objectKernel[2*depth+flipx]);
		o->dx = x + 8 * c0;o->n = c1 - c0 + 1;o->colour = e[10];
		o->cells = _far(_rd24(e+4)) + (flipx ? w - 1 - c1 : c0);
		o->set = e[12] == 0xFF ? layFont : _far(e[12] << 11);
		o->gl = depth == 0 ? 1 : depth * 4;
		o->stride = e[13] ? e[13] : w;
		o->cost = (LAYC_OBJ + o->n * cellCost[depth]) | ((f & 0x60) << 7) | ((f & 8) << 12);
	}
	for (int b = 2;b < LAY_BANDS+2;b++) start[b] += start[b-1];                 // start[b+1]: where band b begins,
	for (int i = 0;i < count;i++) {                                             // moved up as it fills
		lay_obj *o = &O[i];
		if (o->h8 == 0) continue;
		int bottom = o->y + o->h8 - 1;
		int first = o->y < 0 ? 0 : o->y >> 3,last = bottom > 239 ? LAY_BANDS-1 : bottom >> 3;
		for (int b = first;b <= last;b++) W->pool[start[b+1]++] = i;
	}
}                                                                               // Now band b is start[b]..start[b+1]-1

// ***************************************************************************************
//
//      Colours
//
// ***************************************************************************************

static inline void _colour(int c,int r,int g,int b) {
	uint32_t *t = colourTable + 4 * c;
	t[0] = colourTable[4*b+3];t[1] = colourTable[4*g+3];t[2] = colourTable[4*r+3];
}

static void _palette(void) {
	uint32_t a = _rd24(W->latched + 14);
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
	for (int c = 0;c < 256;c++) _colour(c,W->rgb[c][0],W->rgb[c][1],W->rgb[c][2]);
}

// ***************************************************************************************
//
//      The copper: the start of a GRAD or TABLE (the rest is in lay_copper.S).
//      A step is the difference / lines as 8.24, rounded down: never past the target.
//
// ***************************************************************************************

static fx_slot *RAMFUNC _slot(fx_copper *c,int e) {
	for (int s = 0;s < CU_SLOTS;s++) if (c->slot[s].entry == e) c->active &= ~(1u << s);
	int s = 0;while (s < CU_SLOTS - 1 && (c->active >> s & 1)) s++;
	c->active |= 1u << s;
	c->slot[s].entry = e;
	return &c->slot[s];
}

static inline uint32_t _step(int from,int to,int n,uint32_t part) {
	uint32_t m = from > to ? from - to : to - from;
	uint32_t d = n == 1 ? m << 24 : (m * part) << 8;
	return from > to ? -d : d;
}

#define RD(a) cpuMemory[(uint16_t)(a)]

void RAMFUNC fx_copper_cmd(fx_copper *c,uint32_t y) {
	uint32_t pc = c->pc;
	uint8_t op = RD(pc);
	int e = (c->bank + (op & 15)) & 255,n = RD(pc+1);
	if (n == 0) n = 256;
	(void)y;
	c->starts++;
	if (op >> 4 == 2) {                                                         // GRAD
		uint32_t part = 65536 / n;
		fx_slot *s = _slot(c,e);
		const uint8_t *f = c->rgb[e];
		s->tgt[0] = RD(pc+2);s->tgt[1] = RD(pc+3);s->tgt[2] = RD(pc+4);pc += 5;
		s->type = 0;s->count = n;
		s->acc_r = f[0] << 24 | 1u << 23;s->d_r = _step(f[0],s->tgt[0],n,part);
		s->acc_g = f[1] << 24 | 1u << 23;s->d_g = _step(f[1],s->tgt[1],n,part);
		s->acc_b = f[2] << 24 | 1u << 23;s->d_b = _step(f[2],s->tgt[2],n,part);
	} else {                                                                    // TABLE
		uint32_t a = RD(pc+2) | RD(pc+3) << 8;pc += 4;
		for (int s = 0;s < CU_SLOTS;s++) if (c->slot[s].entry == e) c->active &= ~(1u << s);
		uint8_t *f = c->rgb[e];
		f[0] = RD(a);f[1] = RD(a+1);f[2] = RD(a+2);
		_colour(e,f[0],f[1],f[2]);
		if (n > 1) {
			fx_slot *s = _slot(c,e);
			s->type = 1;s->count = n - 1;s->acc_b = (a + 3) & 0xFFFF;
		}
	}
	c->pc = pc & 0xFFFF;
}

// ***************************************************************************************
//
//      A layer mode begins: where to work, and the firmware's characters, 8 bytes each.
//
// ***************************************************************************************

void LAYStart(lay_work *work,lay_obj *objects,const uint8_t *font) {
	W = work;O = objects;layFont = font;regsNow = 0;
	faultsSeen = layFaults;
}

// ***************************************************************************************
//
//      In the vertical blank: report on the frame shown, take over the registers and
//      objects if the program says so (FLIP), colours, and the copper from the start.
//      hdmiSound: sound goes over HDMI while this frame is sent.
//
// ***************************************************************************************

void LAYFrame(uint16_t regs,int hdmiSound) {
	#define REG(o) cpuMemory[(uint16_t)(regs + (o))]
	lineBudget = hdmiSound ? LAYC_BUDGET(LAYC_LOOP_SOUND) : LAYC_BUDGET(LAYC_LOOP);
	if (regs != regsNow) regsNow = 0;
	if (regsNow != 0) {
		if (layFaults != faultsSeen) status |= 16;                              // It read where no memory is
		REG(2) = status;REG(3) = dropLines;REG(4) = dropMin;
	}
	faultsSeen = layFaults;
	REG(5) = ++frame;
	uint8_t flip = REG(1);
	if (regsNow == 0 || flip != 0) {
		for (int i = 0;i < 96;i++) W->latched[i] = REG(i);
		if (flip < 0x80) REG(1) = 0;
		regsNow = regs;
		_objects();
	}
	for (int i = 0;i < 96;i++) W->live[i] = W->latched[i];                      // Copper changes last a frame
	for (int l = 0;l < 4;l++) _prepareLayer(l);                                 // (and its tiles are counted again)
	_whichLayers();
	_palette();
	fx_copper *c = &W->copper;
	uint32_t list = RD16(W->latched,12);
	c->pal = colourTable;c->lut = colourTable + 3;c->rgb = W->rgb;c->mem = cpuMemory;
	c->live = W->live;c->regmask = regmask9;
	c->active = c->bank = c->dirty = 0;
	for (int s = 0;s < CU_SLOTS;s++) c->slot[s].entry = 0;
	c->pc = list;c->wait = list ? 0 : 0xFFFF;
	status = bucketStatus;dropMin = bucketDropMin;dropLines = 0;
}

// ***************************************************************************************
//
//      A line. What does not fit in its time by the costs above is left out: layers
//      from the front, objects from the end of the table.
//
// ***************************************************************************************

void RAMFUNC LAYLine(int y,uint32_t *tmds) {
	lay_work *w = W;
	fx_copper *c = &w->copper;
	int budget = lineBudget - LAYC_COPPER;

	if (c->active != 0 || (uint32_t)y >= c->wait) {                             // The copper
		for (uint32_t a = c->active;a != 0;a >>= 1) if (a & 1) budget -= LAYC_CRUN;
		if ((uint32_t)y >= c->wait) budget -= LAYC_CDUE;
		c->ran = c->starts = 0;
		fx_copper_full(c,y);
		budget -= c->ran * LAYC_CCMD + c->starts * LAYC_CSTART;
		if (c->dirty != 0) {                                                    // It wrote registers
			for (int l = 0;l < 4;l++) {
				if (c->dirty & (4 << l)) { _prepareLayer(l);budget -= LAYC_CLAYER; }
			}
			_whichLayers();
			c->dirty = 0;
		}
	}

	int on = layersOn,first = firstLayer;                                       // The layers that fit
	if (first < 0) budget -= LAYC_CLEAR;
	for (int l = 0;l < 4;l++) {
		if (on >> l & 1) {
			if (kind[l] & 4) cost[l] = _transparentCost(l,y);
			if (cost[l] <= budget) budget -= cost[l];
			else { on &= ~(1 << l);status |= 8; }
		}
	}

	uint8_t *idx = accepted + LAY_OBJECTS;                                      // The objects that fit; stored from
	int inLayers = 0;                                                           // the end: object 0 is drawn last
	const uint8_t *p = w->pool + w->start[y >> 3],*end = w->pool + w->start[(y >> 3) + 1];
	budget -= LAYC_CAND * (end - p);
	while (p != end) {
		int i = *p++;
		const lay_obj *o = &O[i];
		if ((uint32_t)(y - o->y) >= o->h8) continue;
		budget -= o->cost & 0xFFF;
		if (budget < 0) {                                                       // This one and all after it are not
			if (i < dropMin) dropMin = i;                                       // drawn on this line
			status |= 1;
			if (dropLines != 255) dropLines++;
			break;
		}
		*--idx = i;
		inLayers |= 1 << ((o->cost >> 12) & 3);
	}

	uint32_t *e = w->list,*full = w->list + LAY_LIST - 1;
	uint8_t *view = lineBuffer + LAY_MARGIN;                                    // The first pixel shown
	if (first >= 0 && (on >> first & 1)) {                                      // The first layer is drawn word
		const lay_layer *q = &w->layer[first];                                  // aligned and read shifted
		int sx = q->sx;
		if (q->tabx) sx += q->tabx[y];
		view += sx & ((1 << q->lw) - 1);
	} else {
		e[0] = H(lb_fill);e[1] = (uint32_t)(uintptr_t)view;e[2] = 84;e[3] = w->live[11] * 0x01010101u;
		e += 4;
	}
	for (int l = first < 0 ? 0 : first;l < 4;l++) {
		if (on >> l & 1) e = lb_layer_entries(e,&w->layer[l],y,view);
		if (!(inLayers >> l & 1)) continue;
		const uint8_t *from = idx;
		int n = accepted + LAY_OBJECTS - idx;
		uint8_t some[16];
		while (n > 0) {
			int k;
			const uint8_t *list = from;
			if (inLayers == 1 << l) {                                           // All in this layer
				k = n > 16 ? 16 : n;
				from += k;n -= k;
			} else {
				for (k = 0;n > 0 && k < 16;n--) {
					int i = *from++;
					if (((O[i].cost >> 12) & 3) == l) some[k++] = i;
				}
				list = some;
				if (k == 0) break;
			}
			if (full - e < 6 * 16 + 14) { *e = H(lb_end);lb_run(w->list);e = w->list; }
			e = lb_obj_entries(e,O,list,k,y,view);
		}
		if (full - e < 14) { *e = H(lb_end);lb_run(w->list);e = w->list; }
	}
	*e = H(lb_end);
	lb_run(w->list);
#ifdef LAY_BENCH
	extern uint8_t *benchView;benchView = view;
#endif
	line_lut320(tmds,view,colourTable);
}
