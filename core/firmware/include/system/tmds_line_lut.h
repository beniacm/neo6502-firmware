/* tiles/tiles.h -- prototypes of tiles/kernel.S and tiles/setup.c (see NOTES.md) */
#ifndef TILES_H
#define TILES_H
#include <stdint.h>

/* Tables: 256 entries x 16 bytes = 4 KB, 4-byte aligned, any RAM (main RAM: it does not fit scratch).
 * Entry = { blue word, green word, red word, 0 }.  4bpp pair table: entry lo|hi<<4 (low nibble = left
 * pixel).  8bpp colour table: entry c, both pixels of the word colour c (doubled). */

/* --- line encoders: 640-pixel line, out = 3 lanes x 320 words (blue, +1280 green, +2560 red) --- */
/* 320 bytes at src, ANY byte alignment (start address = fine scroll: 1 pixel at 8bpp/320, 2 at 4bpp/640).
 * Reads the aligned words around the line (<= 3 bytes either side). Uses interp0 and interp1. 4061 clocks. */
void line_lut320(uint32_t *out, const uint8_t *src, const uint32_t *tab);
/* 320 words, each the address of a table entry (tab + 16*index). No interpolator. 3682 clocks. */
void line_ptr320(uint32_t *out, const uint32_t *ptr);

/* --- character modes (4bpp kernels: kept as they are, no further work) --- */
/* 80 cells of 8 pixels, 4bpp, 32-byte tiles; map word aligned; tilerow = tiles + row*4. 4122 clocks. */
void tiles_ncm8(uint32_t *out, const uint8_t *map, const uint8_t *tilerow, const uint32_t *pairtab);
/* 40 cells of 8 bytes, 64-byte tiles, tilerow = tiles + row*8: NCM 16 pixel cells (pair table) or
 * FCM 8 pixels doubled (colour table). 4012 clocks. */
void tiles_ncm16(uint32_t *out, const uint8_t *map, const uint8_t *tilerow, const uint32_t *tab);
void tiles_fcm(uint32_t *out, const uint8_t *map, const uint8_t *tilerow, const uint32_t *coltab);

/* --- setup.c: palettes are r,g,b bytes --- */
extern const uint16_t tmds_zsym[256];                 /* 8-bit level -> balanced symbol, <= 5 transitions */
void tiles_pal8_build(uint32_t *coltab, const uint8_t (*pal)[3]);      /* 256 colours: 8980 clocks */
void tiles_pal8_set(uint32_t *coltab, unsigned c, const uint8_t *rgb); /* one colour: 41 clocks */
void tiles_pal4_build(uint32_t *pairtab, const uint8_t (*pal)[3]);     /* 16 colours: 6600 clocks */
void tiles_pal4_set(uint32_t *pairtab, unsigned i, const uint8_t *rgb);/* one colour: 857 clocks */
#endif
