// ***************************************************************************************
// ***************************************************************************************
//
//   	Name :   	dvi_320x240x256.cpp
//   	Authors :  	Paul Robson (paul@robsons.org.uk)
//           		Luke Wren (PicoDVI Library)
//            		Phillip Burgess (adafruit extensions used to understand it)
//   	Date :   	20th November 2023
//   	Reviewed : 	No
//   	Purpose :  	Pico DVI driver
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include "system/dvi_video.h"

#include "pico/multicore.h"
#include "hardware/vreg.h"
#include "dvi.h"
#include "dvi_serialiser.h"
#include "system/common_dvi_pin_configs.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/clocks.h"
#include "hardware/interp.h"
#include "hardware/structs/systick.h"
extern "C" {
#include "text/text.h"
#include "system/tmds_line_lut.h"
#include "layers/layers.h"
#include "layers/lay8.h"
#include "hdmi/hdmi_sound.h"
}

// ***************************************************************************************
//
//                      Configuration for DVI
//
// ***************************************************************************************

// DVDD 1.2V (1.1V seems ok too)
#define FRAME_WIDTH 320
#define FRAME_HEIGHT 240
#define VREG_VSEL VREG_VOLTAGE_1_20

// ***************************************************************************************
//
//                        DVI Generation Data
//
// ***************************************************************************************

struct dvi_inst dvi0;                                                			// DVI information structure

static uint16_t palette[16];                                       				// Colours 0..15 as RGB565 (mode 7)
uint32_t colourTable[272*4];                                                    // Colour -> blue, green, red words of
																				// two pixels; the 4th: level -> word
																				// (mode 8: symbols of one, 16 more)
uint8_t  *screenMemory;                                           				// Graphics RAM (max 320x240)
uint16_t frameCounter = 0;                                       				// Frames sent.

bool  isInitialised = false;                                      				// Only start core once.

volatile unsigned int dvi_vertical_repeat = 2;                                  // PicoDVI's (dvi_repeat.h)

const uint8_t *cursorImage = NULL; 												// Cursor status
uint16_t xCursor,yCursor,wCursor,hCursor;
bool cursorEnabled = false;

// ***************************************************************************************
//
//      RAM copies of the SDK interp_save/restore, which PicoDVI's TMDS encoder calls
//      every scanline. The SDK versions are in flash. Linked with --wrap.
//
// ***************************************************************************************

extern "C" void __not_in_flash_func(__wrap_interp_save)(interp_hw_t *interp, interp_hw_save_t *saver) {
	saver->accum[0] = interp->accum[0];
	saver->accum[1] = interp->accum[1];
	saver->base[0] = interp->base[0];
	saver->base[1] = interp->base[1];
	saver->base[2] = interp->base[2];
	saver->ctrl[0] = interp->ctrl[0];
	saver->ctrl[1] = interp->ctrl[1];
}

extern "C" void __not_in_flash_func(__wrap_interp_restore)(interp_hw_t *interp, interp_hw_save_t *saver) {
	interp->accum[0] = saver->accum[0];
	interp->accum[1] = saver->accum[1];
	interp->base[0] = saver->base[0];
	interp->base[1] = saver->base[1];
	interp->base[2] = saver->base[2];
	interp->ctrl[0] = saver->ctrl[0];
	interp->ctrl[1] = saver->ctrl[1];
}

// ***************************************************************************************
//
//      Core 1 makes every line itself, in one of three ways, chosen at each vertical
//      blank:
//
//      320 x 240: a line of the graphics display through the colour table (and the
//      mouse cursor), each line sent twice (PicoDVI's vertical repeat 2).
//
//      640 x 480: retro screen mode 7, 80 x 60 text read from 6502 memory as the
//      lines are sent. A line of 640 pixels has to be made in the time it is shown
//      (8000 clocks, and PicoDVI keeps no line in reserve): the text kernel (text/)
//      writes the three lanes in one pass, 12 words a character, from a table of
//      16 KB which has the words of every ink and paper for the four patterns of two
//      pixels. The table is made in each vertical blank from the first 16 colours of
//      the palette, and lies at the end of the display memory, which is not shown
//      meanwhile. A row's characters and colours are taken on its first line.
//
//      320 x 240 from layers and objects, retro screen mode 9 (layers/layers.c).
//
//      640 x 480, two windows of 80 column text and objects over them, retro screen
//      mode 8 (layers/lay8.c): the text kernel again, with two fonts and two tables
//      at the end of the display memory (36 KB), then the objects drawn over the
//      finished line.
//
//      Mode 7's tables and the work areas of modes 8 and 9 are the same memory, and
//      modes 8 and 9 keep their objects where the sprites are and take the firmware's
//      characters from a table of the retro screens: see RSCLayerMode.
//
//      Sound over HDMI (hdmi/hdmi_sound.h) is switched here too, in the vertical
//      blank. While it is on the DVI interrupt takes about 600 clocks more of every
//      line, and modes 8 and 9 are told so: their lines may cost less (the frame's
//      budget; see lay8.c and layers.c). Mode 7 and 320 x 240 have the time anyway.
//
// ***************************************************************************************

static union {
	struct {
		uint8_t  font[8][256];                                                  // Font row l of every character,
		uint32_t rec[160];                                                      // bit 0 the left pixel; the row's
		uint16_t sym[3][16];                                                    // cells (colours' table block,
	} hr;                                                                       // character); the 16 colours as
	lay_work lay;                                                               // TMDS symbols
	lay8_work lay8;
} coreWork __attribute__((aligned(4)));
#define hrFont      coreWork.hr.font
#define hrTable     ((uint32_t *)(screenMemory + MAXGRAPHICSMEMORY - 16384))    // (word aligned: checked at the start)
static_assert(sizeof(lay_work) <= 3072,"mode 9's work area is larger than mode 7's tables");
static_assert(sizeof(lay8_work) <= 3072,"mode 8's work area is larger than mode 7's tables");
static_assert(sizeof(m8_obj) == 24,"mode 8's objects do not fit where the sprites are");
static_assert(LAY_LINE >= 81 * 4,"mode 8's kernel works in mode 9's line");

static volatile uint8_t layerState = 0;                                         // 1: mode 7, 8 or 9 is drawn, 2: it was
static uint8_t coreMode = 0;                                                    // Which of them (core 1's)

static uint8_t  __attribute__((section(".scratch_y.hrreverse")))                // Bit order reversed (in the
                hrReverse[256];                                                 // room below core 0's stack)
static int      hrCursorCol = -1,hrCursorRow = -1;                              // Console cursor cell
static uint16_t hrRegisters = 0;                                                // Register block, 0 = 320 mode

uint32_t dviLateLines = 0,dviMaxClocks = 0;                                     // Statistics
#ifdef HIRES_STATS
static uint32_t *hrStatSum,*hrStatMax;
#endif

//
//      Once a frame, in the vertical blank: the font and the colours.
//
static void _hrFrameSetup(uint16_t r) {
	uint16_t chars = cpuMemory[(uint16_t)(r+3)] | (cpuMemory[(uint16_t)(r+4)] << 8);
	for (int c = 0;c < 256;c++) {
		for (int l = 0;l < 8;l++) {
			uint8_t b = chars ? cpuMemory[(uint16_t)(chars + c * 8 + l)] : RSCHiresFontByte(c,l);
			hrFont[l][c] = hrReverse[b];
		}
	}
	uint8_t rgb[16][3];                                                         // The table again, every frame: a
	for (int i = 0;i < 16;i++) GFXGetPalette(i,rgb[i],rgb[i]+1,rgb[i]+2);       // drawing command may have written
	text_palette_syms(coreWork.hr.sym,rgb);                                     // on it (29000 clocks)
	text_build_table(hrTable,coreWork.hr.sym);
	if (!RSCHiresCursor(&hrCursorCol,&hrCursorRow) || (unsigned)hrCursorCol >= 80) hrCursorRow = -1;
}

//
//      A row's cells, on its first line (900 clocks): where its characters and colours
//      are, and the cursor's cell with ink and paper swapped.
//
static void __not_in_flash_func(_hrRow)(int row) {
	uint16_t r = hrRegisters;
	uint8_t stride = cpuMemory[(uint16_t)(r+15)];
	uint16_t offset = row * (stride ? stride : 80);
	uint16_t screen = (cpuMemory[(uint16_t)(r+1)] | (cpuMemory[(uint16_t)(r+2)] << 8)) + offset;
	uint16_t colour = (cpuMemory[(uint16_t)(r+5)] | (cpuMemory[(uint16_t)(r+6)] << 8)) + offset;
	const uint8_t *ch = cpuMemory + screen,*co = cpuMemory + colour;
	uint8_t copy[160];
	if (screen > 0x10000 - 80 || colour > 0x10000 - 80) {                       // A row across $FFFF (slow)
		for (int i = 0;i < 80;i++) {
			copy[i] = cpuMemory[(uint16_t)(screen + i)];copy[80+i] = cpuMemory[(uint16_t)(colour + i)];
		}
		ch = copy;co = copy + 80;
	}
	text_row_prep(coreWork.hr.rec,ch,co,hrTable,80);
	if (row == hrCursorRow) {
		uint8_t c = co[hrCursorCol];
		coreWork.hr.rec[2*hrCursorCol] = (uint32_t)(hrTable + 16 * (uint8_t)((c >> 4) | (c << 4)));
	}
}

//
//      A 640 pixel line: v is the line in the text, 0..486 (the fine scroll added).
//
static inline void _hrLine(int v,uint32_t *tmds,bool first) {
	if ((v & 7) == 0 || first) _hrRow(v >> 3);
	text_line_rec(tmds,coreWork.hr.rec,hrFont[v & 7]);
}

//
//      A 320 pixel line, 0..239, of the graphics display, sent twice.
//
extern "C" uint8_t layLineBuffer[];                                             // (mode 9's, free in this mode)

static void __not_in_flash_func(_loLine)(int y,uint32_t *tmds) {
	const uint8_t *src = screenMemory + y * FRAME_WIDTH;
	if (cursorEnabled && y >= yCursor && y < yCursor+hCursor && xCursor < 320-16) {	// The mouse cursor
		const uint8_t *cursorData = cursorImage + (y-yCursor) * 16;
		uint8_t *line = layLineBuffer;
		for (int i = 0;i < FRAME_WIDTH/4;i++) ((uint32_t *)line)[i] = ((const uint32_t *)src)[i];
		for (uint16_t i = 0;i < wCursor;i++) if (cursorData[i] != 0xFF) line[xCursor+i] = cursorData[i];
		src = line;
	}
	line_lut320(tmds,src,colourTable);
}

#ifdef HIRES_STATS
static void _loStats(const uint32_t *v) {                                       // Numbers at the bottom, in the picture
	int x = 100;
	for (int k = 0;k < 3;k++) {
		for (uint32_t d = 10000;d > 0;d /= 10,x += 8) {
			for (int l = 0;l < 8;l++) {
				uint8_t b = RSCHiresFontByte('0' + (v[k] / d) % 10,l);
				for (int i = 0;i < 8;i++) screenMemory[(231+l)*320+x+i] = (b & (0x80 >> i)) ? 7 : 0;
			}
		}
		x += 16;
	}
}
#endif

static void _loFrameSetup(void) {
	uint8_t xHit,yHit;
	cursorEnabled = MSEGetCursorDrawInformation(&xCursor,&yCursor); 			// The mouse cursor this frame
	cursorImage = CURGetCurrent(&xHit,&yHit);
	xCursor -= xHit;yCursor -= yHit;
	if (cursorEnabled) {
		wCursor = hCursor = 16;  												// Could be partly drawn
		if (xCursor + 16 >= 320) wCursor = 320-xCursor;
		if (yCursor + 16 >= 240) hCursor = 240-yCursor;
	}
}

//
//      A colour of the colour table; the firmware's palette for mode 9.
//
static inline void _setColour(int c,int r,int g,int b) {
	uint32_t *t = colourTable + 4 * c;
	t[0] = tmdsPair[b];t[1] = tmdsPair[g];t[2] = tmdsPair[r];
}

extern "C" void LAYGetPalette(uint8_t colour,uint8_t *rgb) {
	GFXGetPalette(colour,rgb,rgb+1,rgb+2);
}

static inline uint32_t _clock(void) { return systick_hw->cvr; }

static volatile bool dviHold = false,dviHeld = false;                            // Flash is being written

static void __not_in_flash_func(core1_main)() {
	for (int b = 0;b < 256;b++) {
		uint8_t m = 0;
		for (int i = 0;i < 8;i++) if (b & (0x80 >> i)) m |= 1 << i;
		hrReverse[b] = m;
	}
	for (int i = 0;i < 256;i++) colourTable[4*i+3] = tmdsPair[i];
	systick_hw->rvr = 0xFFFFFF;systick_hw->csr = 0x5;                            // Processor clock, counting down
	dvi_register_irqs_this_core(&dvi0, DMA_IRQ_1);                      		// Enable IRQs
	HDMISoundIrqs();                                                            // (PicoDVI's handler is known now)
	dvi_start(&dvi0);                                           				// Start DVI library
	volatile enum dvi_line_state *vState = &dvi0.timing_state.v_state;
	while (1) {
		while (dviHold) {                                                       // Black lines, with code in RAM only
			dviHeld = true;
			uint32_t *b;
			queue_remove_blocking_u32(&dvi0.q_tmds_free,&b);
			for (int i = 0;i < 960;i++) b[i] = 0x057 | (0x057 << 10);
			queue_add_blocking_u32(&dvi0.q_tmds_valid,&b);
		}
		dviHeld = false;
		while (*vState == DVI_STATE_ACTIVE) {}                                  // Wait for the vertical blank
		uint32_t irq = save_and_disable_interrupts();                           // (the DMA IRQ is on this core)
		uint32_t *tmds;
		while (queue_try_remove_u32(&dvi0.q_tmds_valid,&tmds))                  // Lines not shown go back
			queue_try_add_u32(&dvi0.q_tmds_free,&tmds);
		uint32_t lateNow = dvi0.late_scanline_ctr;
		dviLateLines += lateNow;
		dvi0.late_scanline_ctr = 0;                                             // So the next line is line 0
		hrRegisters = RSCHiresRegisters();
		uint16_t layers = RSCLayerRegisters(),layers8 = 0;                      // Mode 9's registers, or mode 8's
		if (layers != 0 && cpuMemory[layers] != 9) { layers8 = layers;layers = 0; }
		dvi_vertical_repeat = (hrRegisters || layers8) ? 1 : 2;
		HDMISoundSwitch();                                                      // Sound over HDMI on or off, if asked
		bool hdmiSound = hdmiSoundOn;                                           // This frame's lines have less time
		restore_interrupts(irq);

		frameCounter++;
		if (layers != 0) {                                                      // Mode 9: what the program set up
			if (coreMode != 9) {                                                // is taken first, then it may be
				LAYStart(&coreWork.lay,(lay_obj *)SPRWorkArea(),RSCLayerFont());    // interrupted
				coreMode = 9;layerState = 1;
			}
			LAYFrame(layers,hdmiSound);
		} else if (layers8 != 0) {                                              // Mode 8 likewise
			if (coreMode != 8) {
				LAY8Start(&coreWork.lay8,(m8_obj *)SPRWorkArea(),RSCLayerFont(),hrReverse,(uint32_t *)layLineBuffer);
				coreMode = 8;layerState = 1;
			}
			LAY8Frame(layers8,hdmiSound);
		} else {
			if (coreMode == 9 || coreMode == 8) {                               // Mode 8 or 9 has ended: the firmware's
				for (int c = 0;c < 256;c++) {                                   // colours again
					uint8_t rgb[3];
					LAYGetPalette(c,rgb);_setColour(c,rgb[0],rgb[1],rgb[2]);
				}
			}
			if (hrRegisters != 0) { coreMode = 7;layerState = 1; }              // Mode 7 has a table in the display
			else if (coreMode != 0) { coreMode = 0;layerState = 2; }            // memory
		}
		int raster = RSCRasterLine();
		if (raster < 0) IRQFrameTick();  										// Frame interrupt, if on

		if (layers != 0) {                                                      // 320 x 240, layers and objects
#ifdef HIRES_STATS
			static uint32_t sum = 0,mx = 0,late = 0;                            // Timing, in the register block:
			late += lateNow;                                                    // +24 late lines, +26 the longest
			uint16_t v[3] = { (uint16_t)late,(uint16_t)mx,(uint16_t)(sum / 240) };	// line, +28 the mean (clocks)
			for (int i = 0;i < 6;i++) cpuMemory[(uint16_t)(layers + 24 + i)] = ((uint8_t *)v)[i];
			sum = mx = 0;
#endif
			for (int y = 0;y < FRAME_HEIGHT;y++) {
				queue_remove_blocking_u32(&dvi0.q_tmds_free,&tmds);
				uint32_t t0 = _clock();
				LAYLine(y,tmds);
				uint32_t t = (t0 - _clock()) & 0xFFFFFF;
				if (t > dviMaxClocks) dviMaxClocks = t;
#ifdef HIRES_STATS
				sum += t;if (t > mx) mx = t;
#endif
				queue_add_blocking_u32(&dvi0.q_tmds_valid,&tmds);
				if (y == raster) IRQFrameTick();                                // The raster interrupt
				raster = RSCRasterLine();
			}
		} else if (layers8 != 0) {                                              // 640 x 480, text and objects
#ifdef HIRES_STATS
			static uint32_t sum = 0,mx = 0,late = 0;                            // Timing, as mode 9's
			late += lateNow;
			uint16_t v[3] = { (uint16_t)late,(uint16_t)mx,(uint16_t)(sum / 480) };
			for (int i = 0;i < 6;i++) cpuMemory[(uint16_t)(layers8 + 24 + i)] = ((uint8_t *)v)[i];
			sum = mx = 0;
#endif
			for (int y = 0;y < 480;y++) {
				queue_remove_blocking_u32(&dvi0.q_tmds_free,&tmds);
				uint32_t t0 = _clock();
				LAY8Line(y,tmds);
				uint32_t t = (t0 - _clock()) & 0xFFFFFF;
				if (t > dviMaxClocks) dviMaxClocks = t;
#ifdef HIRES_STATS
				sum += t;if (t > mx) mx = t;
#endif
				queue_add_blocking_u32(&dvi0.q_tmds_valid,&tmds);
				if (y == raster) IRQFrameTick();                                // The raster interrupt
				raster = RSCRasterLine();
			}
		} else if (hrRegisters == 0) {                                          // 320 x 240, the graphics display
			_loFrameSetup();
#ifdef HIRES_STATS
			static uint32_t st[3];
			st[0] += lateNow;st[1] /= 240;_loStats(st);st[1] = st[2] = 0;
#endif
			for (int y = 0;y < FRAME_HEIGHT;y++) {
				queue_remove_blocking_u32(&dvi0.q_tmds_free,&tmds);
#ifdef HIRES_STATS
				uint32_t t0 = _clock();
				_loLine(y,tmds);
				uint32_t t = (t0 - _clock()) & 0xFFFFFF;
				st[1] += t;if (t > st[2]) st[2] = t;
#else
				_loLine(y,tmds);
#endif
				queue_add_blocking_u32(&dvi0.q_tmds_valid,&tmds);
			}
		} else {                                                                // 640 x 480, 80 x 60 text
			_hrFrameSetup(hrRegisters);
			int fine = cpuMemory[(uint16_t)(hrRegisters+14)] & 7;
#ifdef HIRES_STATS
			{	static uint32_t sum = 0,mx = 0,lt = 0;
				char txt[48];int n = 0;
				uint32_t v[3] = { lt+lateNow,sum/480,mx };
				for (int k = 0;k < 3;k++) {
					txt[n++] = ' ';txt[n++] = "LAM"[k];txt[n++] = ' ';
					for (uint32_t d = 10000;d > 0;d /= 10) txt[n++] = '0' + (v[k] / d) % 10;
				}
				txt[n] = 0;
				uint16_t sc = cpuMemory[(uint16_t)(hrRegisters+1)] | (cpuMemory[(uint16_t)(hrRegisters+2)] << 8);
				for (int i = 0;txt[i];i++) cpuMemory[(uint16_t)(sc + 4720 + 50 + i)] = txt[i];
				lt = 0;sum = 0;mx = 0;(void)lt;
				hrStatSum = &sum;hrStatMax = &mx;
			}
#endif
			for (int y = 0;y < 480;y++) {
				queue_remove_blocking_u32(&dvi0.q_tmds_free,&tmds);
				uint32_t t0 = _clock();
				_hrLine(y + fine,tmds,y == 0);
				uint32_t t = (t0 - _clock()) & 0xFFFFFF;
				if (t > dviMaxClocks) dviMaxClocks = t;
#ifdef HIRES_STATS
				*hrStatSum += t;if (t > *hrStatMax) *hrStatMax = t;
#endif
				queue_add_blocking_u32(&dvi0.q_tmds_valid,&tmds);
				if (y == raster) IRQFrameTick();                                // The raster interrupt
				raster = RSCRasterLine();
			}
		}
	}
}

// ***************************************************************************************
//
//          Serialiser (e.g. the pinout) for Neo6502
//
// ***************************************************************************************

static const struct dvi_serialiser_cfg pico_neo6502_cfg = {
	.pio = DVI_DEFAULT_PIO_INST,
	.sm_tmds = {0, 1, 2},
	.pins_tmds = {14, 18, 16},
	.pins_clk = 12,
	.invert_diffpairs = true
};

// ***************************************************************************************
//
//                   Called on start.
//
// ***************************************************************************************

void RNDStartMode0(struct GraphicsMode *gMode) {
	screenMemory = gMode->graphicsMemory;                             			// Remember where drawing.
	if (!isInitialised) DVIStart();                                   			// Start hardware, only once (!)
	isInitialised = true;
}

// ***************************************************************************************
//
//          Stop core 1 from using the flash (it sends black lines), and start it again
//
// ***************************************************************************************

void DVIHold(bool hold) {
	dviHold = hold;
	while (isInitialised && dviHeld != hold) {}
}

// ***************************************************************************************
//
//      Mode 9 and the memory it borrows: 0 not used, 1 in use, 2 was in use and is
//      free again (RSCLayerMode then puts things back and says so here).
//
// ***************************************************************************************

int RNDLayerState(void) {
	return layerState;
}

void RNDLayerRestored(void) {
	if (layerState == 2) layerState = 0;
}

// ***************************************************************************************
//
//                      Get frame counter
//
// ***************************************************************************************

int  RNDGetFrameCount(void) {
	return frameCounter;
}

// ***************************************************************************************
//
//       Update the palette of whatever is generating the video
//
// ***************************************************************************************

void RNDSetPalette(uint8_t colour,uint8_t r,uint8_t g,uint8_t b) {
	if (colour < 16) palette[colour] = ((r & 0xF8) << (11-3)) + ((g & 0xFC) << (5-2)) + (b >> 3);
	_setColour(colour,r,g,b);
}

// ***************************************************************************************
//
//       Physically start the DVI hardware - called once, starts up core1.
//
// ***************************************************************************************

void DVIStart(void) {
	vreg_set_voltage(VREG_VSEL);                                      			// Set Voltage on CPU
	sleep_ms(10);
	set_sys_clock_khz(DVI_TIMING.bit_clk_khz, true);                  			// Set the correct clock speed.

	dvi0.timing = &DVI_TIMING;                                        			// Set up timing, config, callback.
	dvi0.ser_cfg = pico_neo6502_cfg;
	dvi0.scanline_callback = NULL;                                     			// Core 1 makes every line
	bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_PROC1_BITS;                    // Core 1 first on the bus: mode 7
																				// needs ~7000 of 8000 clocks a line

	static int lockTmds = -1,lockColour = -1;                                   // PicoDVI's queues get spin locks of
	if (lockTmds < 0) {                                                         // their own: a striped one (16-23) may
		lockTmds = spin_lock_claim_unused(true);                                // be the one a mutex or queue of core 0
		lockColour = spin_lock_claim_unused(true);                              // holds (USB, files), and core 1 then
	}                                                                           // waits with its interrupts off
	RESCUEMark(RS_VIDEO);
	dvi_init(&dvi0,lockTmds,lockColour);                                        // Initialise DVI. 
	HDMISoundInit(&dvi0);                                                       // Sound over HDMI: ready, and off

	BLDPaintStack(1);                                                           // For API 1,14's stack depth
	RESCUEMark(RS_CORE1);multicore_launch_core1(core1_main);RESCUEMark(RS_CORE1_UP);                               			// Start DVI worker core (RP2040 core 1)
}

// ***************************************************************************************
//
//    Date   Revision
//    ====   ========
//
// ***************************************************************************************
