// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      retroscreen.cpp
//      Purpose :   Character and bitmap screens read from 6502 memory, as on the
//                  Commodore PET and the C64's VIC-II.
//
// ***************************************************************************************
// ***************************************************************************************
//
//      The 6502 program keeps a register block in its own memory and passes its
//      address with group 5 function 68. Once a frame the screen, character set
//      or bitmap and colour memory are read from 6502 memory and drawn into the
//      320x240 display, rows 20..219 (200 lines, 40 x 25 cells of 8 x 8), when
//      anything they depend on has changed. The registers are read every frame,
//      so a program changes colours or the mode just by writing them.
//
//      Register block:
//          +0      mode: 0 off, 1 PET text, 2 C64 text, 3 C64 multicolour text,
//                  4 C64 extended background colour text, 5 C64 bitmap,
//                  6 C64 multicolour bitmap
//          +1,2    screen memory, 1000 bytes (bitmap modes: the colour nibbles)
//          +3,4    character set (PET: 128 x 8 bytes, C64: 256 x 8) or bitmap
//                  (8000 bytes, laid out in cells as on the C64)
//          +5,6    colour memory, 1000 bytes, low nibble (C64 modes)
//          +7      border colour  (fills rows 0..19 and 220..239)
//          +8..11  background colours 0..3 ($D021..$D024). PET text uses
//                  +8 as the paper and +9 as the ink colour.
//          +12     console: bit 0 set sends the console to the screen (text
//                  modes 1..4), bit 1 set: the character set has lower case
//                  letters at 1..26 and capitals at 65..90 (else letters of
//                  either case are drawn as 1..26)
//          +13     colour of the console's text in colour memory (C64 modes)
//
//      With the console on, characters written to the console are stored as
//      screen codes in screen memory, at a 40 x 25 cursor of its own, as the
//      PET and C64 screen editors did; the screen scrolls in 6502 memory.
//
//      Colours are written to the low 4 bits of each pixel, which keeps the
//      sprite layer in the high 4 bits, so palette entries 0..15 are the
//      colours. PET codes $80..$FF are drawn inverted, as the PET did.
//
//      Mode 7 is the Neo's own: 80 x 60 text at the full 640 x 480 resolution
//      of the HDMI output. Nothing is drawn into the 320 x 240 display: the
//      video core builds each line from 6502 memory as it is sent (see
//      dvi_320x240x256.cpp), so sprites and graphics are not shown.
//          +1,2    screen memory, 80 x 60 character codes (ASCII for the
//                  console), a row every "stride" bytes
//          +3,4    character set, 256 x 8 bytes, bit 7 the left pixel, or 0
//                  for the firmware's (32..127, and 160..255 inverted)
//          +5,6    colour memory, a byte per cell: ink in the low nibble,
//                  paper in the high one, palette entries 0..15
//          +12,13  console flags (bit 0) and the colour byte it writes. The
//                  console keeps to the screen and colour memory that were in
//                  +1,2 and +5,6 when function 68 was called, so a program can
//                  switch those at a line (set them before calling it)
//          +14     fine vertical scroll, 0..7 lines up (row 60 shows below)
//          +15     stride, bytes from one row to the next (0 = 80)
//          +16,17  interrupt line, 0..479: with the frame interrupt on, the
//                  6502 is interrupted as the display reaches this line
//                  instead of at the vertical blank. $FFFF: the blank.
//      The screen, colour and stride registers are read for each row about
//      one row (8 to 11 lines) before it is shown, so a program interrupted
//      at a line can change them for the rows below it (split screens). The
//      character set, fine scroll and colours 0..15 are read once a frame.
//
// ***************************************************************************************

#include "common.h"

#define RSC_TOP     (20)                                                        // First display line used.
#define RSC_REGS    (14)                                                        // Size of the register block.

static uint16_t rscRegisters = 0;                                               // Register block address, 0 = off.
static uint32_t rscLastHash = 0;                                                // Hash of what was last drawn.
static int      rscLastFrame = -1;                                              // Frame last checked.
static bool     rscForce = true;                                                // Redraw even if unchanged.
static uint32_t rscExpand[256][2];                                              // Bits -> $0F per set pixel, 4 a word.
static bool     rscExpandReady = false;                                         // (mode 9 keeps a font there)
static bool     rscLayerSeen = false;                                           // Modes 8, 9 were on
static uint8_t  rscX = 0,rscY = 0;                                              // Console cursor.
static uint8_t  rscCols = 40,rscRows = 25;                                      // Console size.
static uint16_t rscConScreen = 0,rscConColour = 0;                              // Mode 7 console's memory.
static bool     rscCursorShown = false;                                         // Cursor block on.

// ***************************************************************************************
//
//                                      Helpers
//
// ***************************************************************************************

static inline uint8_t _RSCByte(uint16_t a) { return cpuMemory[a]; }
static inline uint16_t _RSCWord(uint16_t a) { return cpuMemory[a] | (cpuMemory[(uint16_t)(a+1)] << 8); }

static uint32_t _RSCHashArea(uint32_t h,uint16_t address,uint16_t size) {
    while (size--) {
        h = (h ^ cpuMemory[address++]) * 16777619u;                             // FNV-1a, wraps at $FFFF
    }
    return h;
}

static void _RSCSetupExpand(void) {
    for (int b = 0;b < 256;b++) {
        uint32_t w[2] = { 0,0 };
        for (int i = 0;i < 8;i++) {                                             // Pixel 0 = bit 7 = lowest address
            if (b & (0x80 >> i)) w[i >> 2] |= 0x0Fu << ((i & 3) * 8);
        }
        rscExpand[b][0] = w[0];rscExpand[b][1] = w[1];
    }
}

//
//      8 pixels from a bit pattern: ink where set, paper where clear.
//
static inline void _RSCHires(uint8_t *p,uint8_t bits,uint32_t ink4,uint32_t paper4) {
    uint32_t *w = (uint32_t *)p;
    uint32_t m0 = rscExpand[bits][0],m1 = rscExpand[bits][1];
    w[0] = (w[0] & 0xF0F0F0F0u) | (m0 & ink4) | (~m0 & paper4);
    w[1] = (w[1] & 0xF0F0F0F0u) | (m1 & ink4) | (~m1 & paper4);
}

//
//      8 pixels from a multicolour pattern: 4 double-wide pixels, bit pairs
//      selecting colours c[0..3].
//
static inline void _RSCMulti(uint8_t *p,uint8_t bits,const uint8_t *c) {
    for (int i = 0;i < 4;i++) {
        uint8_t col = c[(bits >> 6) & 3];
        p[0] = (p[0] & 0xF0) | col;
        p[1] = (p[1] & 0xF0) | col;
        p += 2;bits <<= 2;
    }
}

static inline uint32_t _RSCFour(uint8_t c) { return (c & 0x0F) * 0x01010101u; }

static void _RSCFillRows(int y,int count,uint8_t colour) {
    uint8_t *p = graphicsMemory + y * 320;
    for (int i = 0;i < count * 320;i++) p[i] = (p[i] & 0xF0) | (colour & 0x0F);
}

// ***************************************************************************************
//
//                                  Draw the screen
//
// ***************************************************************************************

static void _RSCDraw(uint8_t *r) {
    uint8_t mode = r[0];
    uint16_t screen = r[1] | (r[2] << 8);
    uint16_t chars = r[3] | (r[4] << 8);
    uint16_t colour = r[5] | (r[6] << 8);
    uint8_t bg[4] = { (uint8_t)(r[8] & 15),(uint8_t)(r[9] & 15),(uint8_t)(r[10] & 15),(uint8_t)(r[11] & 15) };

    _RSCFillRows(0,RSC_TOP,r[7]);                                               // Border, top and bottom.
    _RSCFillRows(RSC_TOP+200,240-200-RSC_TOP,r[7]);

    for (int row = 0;row < 25;row++) {
        for (int col = 0;col < 40;col++) {
            int cell = row * 40 + col;
            uint8_t code = _RSCByte(screen + cell);
            uint8_t cram = _RSCByte(colour + cell) & 15;
            uint8_t *p = graphicsMemory + (RSC_TOP + row * 8) * 320 + col * 8;
            uint8_t c[4];
            uint8_t flip = (rscCursorShown && (r[12] & 1) && mode <= 4 && row == rscY && col == rscX) ? 0xFF : 0;
            for (int line = 0;line < 8;line++,p += 320) {
                uint8_t bits;
                switch(mode) {
                    case 1:                                                     // PET: 128 glyphs, bit 7 inverts
                        bits = _RSCByte(chars + (code & 0x7F) * 8 + line) ^ flip;
                        if (code & 0x80) bits ^= 0xFF;
                        _RSCHires(p,bits,_RSCFour(bg[1]),_RSCFour(bg[0]));
                        break;
                    case 2:                                                     // C64 text
                        bits = _RSCByte(chars + code * 8 + line) ^ flip;
                        _RSCHires(p,bits,_RSCFour(cram),_RSCFour(bg[0]));
                        break;
                    case 3:                                                     // C64 multicolour text
                        bits = _RSCByte(chars + code * 8 + line) ^ flip;
                        if (cram & 8) {
                            c[0] = bg[0];c[1] = bg[1];c[2] = bg[2];c[3] = cram & 7;
                            _RSCMulti(p,bits,c);
                        } else {
                            _RSCHires(p,bits,_RSCFour(cram),_RSCFour(bg[0]));
                        }
                        break;
                    case 4:                                                     // C64 extended background colour
                        bits = _RSCByte(chars + (code & 0x3F) * 8 + line) ^ flip;
                        _RSCHires(p,bits,_RSCFour(cram),_RSCFour(bg[code >> 6]));
                        break;
                    case 5:                                                     // C64 bitmap: screen nibbles
                        bits = _RSCByte(chars + cell * 8 + line);
                        _RSCHires(p,bits,_RSCFour(code >> 4),_RSCFour(code & 15));
                        break;
                    case 6:                                                     // C64 multicolour bitmap
                        bits = _RSCByte(chars + cell * 8 + line);
                        c[0] = bg[0];c[1] = code >> 4;c[2] = code & 15;c[3] = cram;
                        _RSCMulti(p,bits,c);
                        break;
                }
            }
        }
    }
}

//
//      Hash of everything the picture depends on, to skip unchanged frames.
//
static uint32_t _RSCHash(uint8_t *r) {
    uint8_t mode = r[0];
    uint16_t screen = r[1] | (r[2] << 8);
    uint16_t chars = r[3] | (r[4] << 8);
    uint16_t colour = r[5] | (r[6] << 8);
    uint32_t h = _RSCHashArea(2166136261u,rscRegisters,RSC_REGS);
    h = (h ^ (rscX + (rscY << 8) + (rscCursorShown << 16))) * 16777619u;     // The console cursor
    h = _RSCHashArea(h,screen,1000);
    if (mode >= 2 && mode != 5) h = _RSCHashArea(h,colour,1000);
    uint16_t size = (mode == 1) ? 1024 : (mode >= 5) ? 8000 : (mode == 4) ? 512 : 2048;
    return _RSCHashArea(h,chars,size);
}

// ***************************************************************************************
//
//                      The console, on a text mode screen
//
// ***************************************************************************************

static bool _RSCConsoleOn(void) {
    if (rscRegisters == 0) return false;
    uint8_t mode = _RSCByte(rscRegisters);
    if ((_RSCByte(rscRegisters + 12) & 1) == 0 || mode == 0 || (mode > 4 && mode != 7)) return false;
    uint8_t cols = (mode == 7) ? 80 : 40,rows = (mode == 7) ? 60 : 25;
    if (cols != rscCols || rows != rscRows) {                                   // Changed to or from mode 7
        rscCols = cols;rscRows = rows;rscX = rscY = 0;
    }
    return true;
}

bool RSCConsoleActive(void) {
    return _RSCConsoleOn();
}

void RSCConsoleSize(uint8_t *width,uint8_t *height) {
    *width = rscCols;*height = rscRows;
}

static uint8_t _RSCScreenCode(int c,bool lowerCase) {
    if (c >= 'a' && c <= 'z') return c - 0x60;                                  // 1..26 in either set
    if (c >= 'A' && c <= 'Z') return lowerCase ? c : c - 0x40;                  // 65..90 or 1..26
    if (c >= 0x40 && c <= 0x5E) return c - 0x40;                                // @ [ \ ] ^
    switch(c) {
        case '_':   return 0x64;                                                // A low line
        case '`':   return 0x27;
        case '{':   return 0x1B;
        case '|':   return 0x5D;                                                // A vertical line
        case '}':   return 0x1D;
        case '~':   return 0x2D;
    }
    return (uint8_t)c;                                                          // 32..63 are the same
}

static void _RSCConsoleMemory(uint16_t *screen,uint16_t *colour) {
    bool hires = (_RSCByte(rscRegisters) == 7);
    *screen = hires ? rscConScreen : _RSCWord(rscRegisters + 1);
    *colour = hires ? rscConColour : _RSCWord(rscRegisters + 5);
}

static void _RSCPut(uint16_t offset,uint8_t code) {
    uint16_t screen,colour;
    _RSCConsoleMemory(&screen,&colour);
    uint8_t mode = _RSCByte(rscRegisters);
    cpuMemory[(uint16_t)(screen + offset)] = code;
    if (mode >= 2) cpuMemory[(uint16_t)(colour + offset)] = _RSCByte(rscRegisters + 13) & ((mode == 7) ? 0xFF : 15);
}

static void _RSCMove(uint16_t to,uint16_t from,uint16_t count) {               // Screen (and colour) cells.
    uint16_t screen,colour;
    _RSCConsoleMemory(&screen,&colour);
    bool hasColour = _RSCByte(rscRegisters) >= 2;
    for (uint16_t i = 0;i < count;i++) {
        uint16_t t = (to < from) ? to + i : to + count - 1 - i;                 // Either direction
        uint16_t f = (to < from) ? from + i : from + count - 1 - i;
        cpuMemory[(uint16_t)(screen + t)] = cpuMemory[(uint16_t)(screen + f)];
        if (hasColour) cpuMemory[(uint16_t)(colour + t)] = cpuMemory[(uint16_t)(colour + f)];
    }
}

static void _RSCLineFeed(void) {
    if (++rscY == rscRows) {                                                    // Scroll up a line
        rscY = rscRows - 1;
        uint16_t last = rscY * rscCols;
        _RSCMove(0,rscCols,last);
        for (int i = 0;i < rscCols;i++) _RSCPut(last + i,0x20);
    }
}

//
//      Returns true if the console is on the retro screen, and so has dealt with c.
//
bool RSCConsoleWrite(int c) {
    if (!_RSCConsoleOn()) return false;
    switch(c) {
        case CC_LEFT:   if (rscX-- == 0) rscX = rscCols - 1;break;
        case CC_RIGHT:  if (++rscX == rscCols) rscX = 0;break;
        case CC_UP:     rscY = (rscY + rscRows - 1) % rscRows;break;
        case CC_DOWN:   rscY = (rscY + 1) % rscRows;break;
        case CC_HOME:   rscX = rscY = 0;break;
        case CC_TAB:    do { RSCConsoleWrite(' '); } while (rscX % 8 != 0);break;
        case CC_LF:     _RSCLineFeed();break;
        case CC_ENTER:  rscX = 0;_RSCLineFeed();break;
        case CC_REVERSE:rscCursorShown = !rscCursorShown;break;
        case CC_CLS:
            for (int i = 0;i < rscCols * rscRows;i++) _RSCPut(i,0x20);
            rscX = rscY = 0;
            break;
        case CC_BACKSPACE:                                                      // Back, and close up the line
            if (rscX == 0) {
                if (rscY == 0) break;
                rscY--;rscX = rscCols - 1;
            } else {
                rscX--;
            }
            _RSCMove(rscY * rscCols + rscX,rscY * rscCols + rscX + 1,rscCols - 1 - rscX);
            _RSCPut(rscY * rscCols + rscCols - 1,0x20);
            break;
        default:
            if (c >= ' ' && c < 127) {
                uint8_t code = (_RSCByte(rscRegisters) == 7) ? c : _RSCScreenCode(c,(_RSCByte(rscRegisters + 12) & 2) != 0);
                _RSCPut(rscY * rscCols + rscX,code);
                if (++rscX == rscCols) { rscX = 0;_RSCLineFeed(); }
            } else if (c >= 0x80 && c < 0x90) {                                 // Text colour (mode 7: the ink)
                uint16_t a = rscRegisters + 13;
                cpuMemory[a] = (_RSCByte(rscRegisters) == 7) ? ((cpuMemory[a] & 0xF0) | (c & 15)) : (c & 15);
            } else if (c >= 0x90 && c < 0xA0 && _RSCByte(rscRegisters) == 7) {   // Mode 7: the paper
                uint16_t a = rscRegisters + 13;
                cpuMemory[a] = (cpuMemory[a] & 0x0F) | ((c & 15) << 4);
            }
            break;
    }
    return true;
}

bool RSCConsoleSetCursor(uint8_t x,uint8_t y,uint8_t *error) {
    if (!_RSCConsoleOn()) return false;
    *error = (x >= rscCols || y >= rscRows) ? 1 : 0;
    if (*error == 0) { rscX = x;rscY = y; }
    return true;
}

bool RSCConsoleGetCursor(uint8_t *x,uint8_t *y) {
    if (!_RSCConsoleOn()) return false;
    *x = rscX;*y = rscY;
    return true;
}

// ***************************************************************************************
//
//                                  Public interface
//
// ***************************************************************************************

void RSCReset(void) {
    rscRegisters = 0;
}

//
//      Set the register block address (0 turns it off). Returns non-zero on error.
//
uint8_t RSCSetRegisters(uint16_t address) {
    if (address > 0x10000 - RSC_REGS) return 1;
    rscRegisters = address;
    rscForce = true;
    if (address != 0) {
        rscConScreen = _RSCWord(address + 1);rscConColour = _RSCWord(address + 5);
    }
    rscX = rscY = 0;rscCursorShown = false;                                     // Console cursor home
    return 0;
}

//
//      Draw now if anything changed (or always, if forced).
//
void RSCUpdate(bool force) {
    if (rscRegisters == 0) return;
    uint8_t r[RSC_REGS];
    for (int i = 0;i < RSC_REGS;i++) r[i] = _RSCByte(rscRegisters + i);
    if (r[0] == 0 || r[0] > 6) return;                                          // Off, or not a mode
    if (RSCLayerMode()) return;
    if (!rscExpandReady) { _RSCSetupExpand();rscExpandReady = true; }
    uint32_t h = _RSCHash(r);
    if (h == rscLastHash && !force && !rscForce) return;
    rscLastHash = h;rscForce = false;
    _RSCDraw(r);
}

//
//      Something else drew on the display: draw the retro screen again next frame.
//
void RSCTouch(void) {
    rscForce = true;
}

// ***************************************************************************************
//
//                  Mode 7, 80 x 60 text, for the video core and the emulator
//
// ***************************************************************************************

//
//      The register block's address if mode 7 is on, else 0.
//
uint16_t RSCHiresRegisters(void) {
    uint16_t r = rscRegisters;
    return (r != 0 && cpuMemory[r] == 7) ? r : 0;
}

//
//      The same for modes 8 and 9 (layers and objects).
//
uint16_t RSCLayerRegisters(void) {
    uint16_t r = rscRegisters;
    return (r != 0 && (cpuMemory[r] == 8 || cpuMemory[r] == 9)) ? r : 0;
}

//
//      Modes 8 and 9 use memory that belongs to others: the display memory holds
//      tiles and maps, and on the board the video core keeps mode 9's objects where
//      the sprites are and its copy of the firmware's characters in rscExpand. True
//      while one of them is on: the console then only writes to its own memory, the
//      sprite functions do nothing. When the mode has ended this waits until the
//      video core has let go (the next vertical blank), resets the sprites and
//      draws the console again.
//
bool RSCLayerMode(void) {
    if (RSCLayerRegisters() != 0 || RSCHiresRegisters() != 0) { rscLayerSeen = true;return true; }
    if (!rscLayerSeen && RNDLayerState() == 0) return false;
    while (RNDLayerState() == 1) {}
    rscLayerSeen = false;
    RNDLayerRestored();
    rscExpandReady = false;
    SPRResetAll();
    CONRepaint();
    return false;
}

//
//      The firmware's characters, 8 bytes each, for mode 9's objects (video core).
//
const uint8_t *RSCLayerFont(void) {
    uint8_t *font = (uint8_t *)rscExpand;
    for (int c = 0;c < 256;c++) {
        for (int l = 0;l < 8;l++) font[c * 8 + l] = RSCHiresFontByte(c,l);
    }
    return font;
}

//
//      The console's cursor cell, if it is shown on the mode 7 screen.
//
bool RSCHiresCursor(int *col,int *row) {
    uint16_t r = RSCHiresRegisters();
    if (r == 0 || !rscCursorShown || (cpuMemory[(uint16_t)(r + 12)] & 1) == 0 || rscCols != 80) return false;
    *col = rscX;*row = rscY;
    return true;
}

//
//      The line at which the frame interrupt comes, or -1 for the vertical blank.
//      The video core asks on every line, and has no time on a line of mode 7 to wait
//      for the flash: this is in RAM, and calls nothing.
//
#ifdef PICO
int __not_in_flash_func(RSCRasterLine)(void) {
#else
int RSCRasterLine(void) {
#endif
    uint16_t r = rscRegisters;
    if (r == 0) return -1;
    uint8_t mode = cpuMemory[r];
    if (mode == 8 || mode == 9) {                                               // (mode 9 has 240 lines)
        uint16_t line = _RSCWord(r + 6);
        return (line < (mode == 9 ? 240 : 480)) ? line : -1;
    }
    if (mode != 7) return -1;
    uint16_t line = _RSCWord(r + 16);
    return (line < 480) ? line : -1;
}

//
//      The firmware's character set as mode 7 uses it: 32..127 from the console
//      font, 160..255 the same inverted, the rest blank. Bit 7 the left pixel.
//
uint8_t RSCHiresFontByte(uint8_t code,int line) {
    int c = code & 0x7F;
    uint8_t b = (c >= 32) ? font_5x7[(c - 32) * 8 + line] : 0;
    return (code >= 0xA0) ? b ^ 0xFF : b;
}

//
//      One line, 0..479, as 640 colours 0..15, called in order. The emulator's
//      (the video core has a faster one). As there, a row's registers are read
//      at the first line of the row before it, rows 0 and 1 at line 0.
//
static void _RSCHiresRow(uint16_t r,int row,uint16_t *address) {
    uint8_t stride = cpuMemory[(uint16_t)(r + 15)];
    uint16_t offset = row * (stride ? stride : 80);
    address[0] = _RSCWord(r + 1) + offset;
    address[1] = _RSCWord(r + 5) + offset;
}

void RSCHiresLine(int y,uint8_t *pix) {
    static uint8_t fine = 0;
    static uint16_t now[2],next[2];                                             // Screen and colour address
    uint16_t r = RSCHiresRegisters();
    if (r == 0) { memset(pix,0,640);return; }
    if (y == 0) fine = cpuMemory[(uint16_t)(r + 14)] & 7;
    int v = y + fine,row = v >> 3,line = v & 7;
    uint16_t chars = _RSCWord(r + 3);
    if (y == 0) {
        _RSCHiresRow(r,0,now);_RSCHiresRow(r,1,next);
    } else if (line == 0) {
        now[0] = next[0];now[1] = next[1];
        _RSCHiresRow(r,row+1,next);
    }
    int ccol = -1,crow = -1;
    RSCHiresCursor(&ccol,&crow);
    for (int c = 0;c < 80;c++) {
        uint8_t code = cpuMemory[(uint16_t)(now[0] + c)];
        uint8_t attr = cpuMemory[(uint16_t)(now[1] + c)];
        if (row == crow && c == ccol) attr = (attr >> 4) | (attr << 4);         // The cursor: ink and paper swapped
        uint8_t bits = chars ? cpuMemory[(uint16_t)(chars + code * 8 + line)] : RSCHiresFontByte(code,line);
        for (int i = 0;i < 8;i++) *pix++ = (bits & (0x80 >> i)) ? (attr & 15) : (attr >> 4);
    }
}

//
//      Called from the polling loop: at most once a frame.
//
void RSCSync(void) {
    RSCLayerMode();                                                             // (puts things back after it)
    if (rscRegisters == 0) return;
    int frame = RNDGetFrameCount();
    if (frame == rscLastFrame) return;
    rscLastFrame = frame;
    RSCUpdate(false);
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//
// ***************************************************************************************
