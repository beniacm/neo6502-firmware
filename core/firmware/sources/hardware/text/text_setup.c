/* text/setup.c -- vertical blank / init side of the 80 column text kernel (text/kernel.S).
 * Original code. Plain C, any core; nothing here runs per line.
 *
 * Tables:
 *   colour table ct: 256 colour bytes x 4 pixel pairs x 16 bytes = 16 KB, word aligned, main RAM
 *       (or the video RAM: it is read 4 entries a cell).  ct[col*16 + b*4 + lane], lane 0 B, 1 G,
 *       2 R, 3 unused; b bit 0 = left pixel is ink, bit 1 = right pixel is ink;
 *       col = ink (low nibble) | paper << 4.
 *   font: 8 row tables of 256 bytes (row r of char c at font[r*256 + c]), bit 0 = leftmost pixel.
 *       2 KB a set, anywhere in main RAM; the kernel takes the row as a pointer.
 */
#include <stdint.h>
#include "text.h"

/* zerosym.table(5) (DC balanced, <= 5 transitions), nearest valid level, ties low: 0 -> 7, 255 -> 249 */
const uint16_t text_zsym[256] = {
    0x057,0x057,0x057,0x057,0x057,0x057,0x057,0x057,0x307,0x307,0x307,0x307,0x307,0x1f0,0x1f0,0x1f0,
    0x1f0,0x10f,0x10f,0x30e,0x30e,0x30d,0x30d,0x0a7,0x0a7,0x05d,0x05d,0x25c,0x05e,0x05e,0x05e,0x3e0,
    0x3e0,0x3e0,0x11e,0x1e1,0x1e1,0x31c,0x1e2,0x11d,0x11d,0x319,0x319,0x0b3,0x1e4,0x11b,0x11b,0x04f,
    0x04f,0x04f,0x313,0x313,0x313,0x0b9,0x247,0x2b8,0x1e8,0x117,0x0bc,0x316,0x316,0x316,0x316,0x3c1,
    0x3c1,0x3c1,0x3c1,0x06b,0x13c,0x1c3,0x1c3,0x3c2,0x3c2,0x338,0x1c6,0x139,0x06e,0x3c4,0x3c4,0x1c5,
    0x1c5,0x331,0x331,0x09b,0x1cc,0x133,0x133,0x067,0x067,0x3c8,0x263,0x1c9,0x09e,0x334,0x334,0x334,
    0x075,0x075,0x075,0x274,0x076,0x076,0x076,0x1d8,0x1d8,0x127,0x127,0x073,0x271,0x28e,0x28e,0x08f,
    0x07a,0x3d0,0x3d0,0x1d1,0x1d1,0x079,0x287,0x278,0x278,0x07c,0x07c,0x07c,0x07c,0x07c,0x07c,0x07c,
    0x383,0x383,0x383,0x383,0x383,0x383,0x383,0x178,0x178,0x187,0x187,0x386,0x386,0x22e,0x385,0x02f,
    0x02f,0x370,0x18e,0x171,0x171,0x38c,0x227,0x18d,0x18d,0x0dc,0x0dc,0x0dc,0x18b,0x18b,0x18b,0x38a,
    0x38a,0x361,0x361,0x0cb,0x19c,0x163,0x163,0x037,0x037,0x398,0x233,0x199,0x0ce,0x364,0x364,0x364,
    0x23a,0x23a,0x391,0x03b,0x239,0x193,0x193,0x0c7,0x0c7,0x03d,0x2c3,0x23c,0x03e,0x394,0x394,0x394,
    0x394,0x343,0x343,0x343,0x343,0x0e9,0x217,0x2e8,0x1b8,0x147,0x0ec,0x346,0x346,0x346,0x346,0x3b0,
    0x3b0,0x3b0,0x21b,0x1b1,0x0e6,0x34c,0x34c,0x21d,0x21d,0x2e2,0x2e2,0x0e3,0x2e1,0x21e,0x21e,0x01f,
    0x01f,0x0f4,0x0f4,0x0f4,0x1a3,0x1a3,0x1a3,0x3a2,0x0f2,0x358,0x358,0x358,0x0f1,0x0f1,0x20f,0x2f0,
    0x2f0,0x2f0,0x2f0,0x0f8,0x0f8,0x0f8,0x0f8,0x0f8,0x3a8,0x3a8,0x3a8,0x3a8,0x3a8,0x3a8,0x3a8,0x3a8
};

/* 16 colours (r,g,b) -> symbols by lane: sym[0][c] blue, sym[1][c] green, sym[2][c] red */
void text_palette_syms(uint16_t sym[3][16], const uint8_t rgb[16][3])
{
    for (int c = 0; c < 16; c++) {
        sym[0][c] = text_zsym[rgb[c][2]];
        sym[1][c] = text_zsym[rgb[c][1]];
        sym[2][c] = text_zsym[rgb[c][0]];
    }
}

/* One colour byte's 64 bytes. */
static inline void entry64(uint32_t *e, uint32_t col, const uint16_t sym[3][16])
{
    uint32_t ink = col & 15, paper = col >> 4;
    for (int l = 0; l < 3; l++) {
        uint32_t i = sym[l][ink], p = sym[l][paper];
        e[0 + l] = p | p << 10;
        e[4 + l] = i | p << 10;
        e[8 + l] = p | i << 10;
        e[12 + l] = i | i << 10;
    }
    e[3] = e[7] = e[11] = e[15] = 0;
}

/* Whole table, 256 colour bytes (vertical blank). */
void text_build_table(uint32_t *ct, const uint16_t sym[3][16])
{
    for (uint32_t col = 0; col < 256; col++)
        entry64(ct + col * 16, col, sym);
}

/* One palette entry changed (a copper effect, a fade): the 31 colour bytes that use it. */
void text_set_colour(uint32_t *ct, const uint16_t sym[3][16], uint32_t c)
{
    for (uint32_t o = 0; o < 16; o++) {
        entry64(ct + (c | o << 4) * 16, c | o << 4, sym);
        if (o != c) entry64(ct + (o | c << 4) * 16, o | c << 4, sym);
    }
}

static inline uint32_t rev8(uint32_t x)
{
    x = (x & 0xf0) >> 4 | (x & 0x0f) << 4;
    x = (x & 0xcc) >> 2 | (x & 0x33) << 2;
    return (x & 0xaa) >> 1 | (x & 0x55) << 1;
}

/* Ordinary font (8 bytes a char, bit 7 = leftmost) -> kernel layout (8 rows x 256, bit 0 =
 * leftmost). Copying: dst 2 KB (nchars <= 256: row r at dst + r*256). */
void text_font_convert(uint8_t *dst, const uint8_t *src, int nchars)
{
    for (int c = 0; c < nchars; c++)
        for (int r = 0; r < 8; r++)
            dst[r * 256 + c] = (uint8_t)rev8(src[c * 8 + r]);
}

/* The same in place: bit reversal, then a 256 x 8 -> 8 x 256 transpose of the 2 KB by cycles of
 * the permutation i -> (i % 8) * 256 + i / 8.  work: 256 bytes (visited marks), e.g. on the stack. */
void text_font_convert_inplace(uint8_t *font, uint8_t *work)
{
    for (int i = 0; i < 2048; i++) font[i] = (uint8_t)rev8(font[i]);
    for (int i = 0; i < 256; i++) work[i] = 0;
    for (int s = 1; s < 2047; s++) {
        if (work[s >> 3] >> (s & 7) & 1) continue;
        int i = s; uint8_t v = font[s];
        do {
            int j = (i & 7) * 256 + (i >> 3);
            uint8_t w = font[j]; font[j] = v; v = w;
            work[i >> 3] |= (uint8_t)(1 << (i & 7));
            i = j;
        } while (i != s);
    }
}

/* Bit reversal table: as the font row of text_line() it shows a conventional 1bpp bitmap
 * (bit 7 = leftmost) through the char kernel (256 bytes). */
void text_rev_table(uint8_t *t)
{
    for (int i = 0; i < 256; i++) t[i] = (uint8_t)rev8(i);
}
