/* text/text.h (from hires-lab/text) -- 80 column text / 8x1 colour line kernels (kernel.S) and their setup (setup.c).
 * All kernels write one 640 pixel line: 3 lanes x 320 words (blue +0, green +1280, red +2560
 * bytes), word aligned. Clocks: bench, RP2040 core 1 (see NOTES.md). */
#ifndef TEXT_H
#define TEXT_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* ---- per line (core 1) ---------------------------------------------------------------------
 * colours: one byte a cell, ink = low nibble, paper = high nibble (16 colours).
 * fontrow: this line's row of a font set in the kernel layout: set + 256*row (any address).
 * ct:      the 16 KB colour table (text_build_table), word aligned.
 * Byte arrays may point straight into 6502 memory unless the 80 (81) bytes cross 0xffff. */
void text_line(uint32_t *out, const uint8_t *chars, const uint8_t *colours,
               const uint8_t *fontrow, const uint32_t *ct);            /* 4606 clocks */
/* 1bpp bitmap line (80 bytes, bit 0 = leftmost) + a colour byte per 8x1: 4364 clocks.
 * A bit 7 = leftmost bitmap: text_line() with chars = bitmap, fontrow = text_rev_table(): 4606. */
void text_line_bits(uint32_t *out, const uint8_t *bits, const uint8_t *colours,
                    const uint32_t *ct);

/* Main text mode, colour byte per cell: once a row (before its first line), then 8 lines.
 * rec: 80 (82 for scrolling) records of 8 bytes, word aligned, main RAM. */
void text_row_prep(uint32_t *rec, const uint8_t *chars, const uint8_t *colours,
                   const uint32_t *ct, unsigned n);                    /* 897 clocks for 80 */
void text_line_rec(uint32_t *out, const uint32_t *rec, const uint8_t *fontrow); /* 4279 */

/* Fine horizontal scroll: 81 cells (records), screen pixel x shows source pixel x + s, s 0..7.
 * Even s exact; odd s approximate (the leftmost pixel of a cell shows its left neighbour's
 * colours where the two colour bytes differ). */
void text_line_scroll(uint32_t *out, const uint8_t *chars, const uint8_t *colours,
                      const uint8_t *fontrow, const uint32_t *ct, unsigned s); /* 4683..5049 */
void text_line_rec_scroll(uint32_t *out, const uint32_t *rec, const uint8_t *fontrow,
                          unsigned s);                                       /* 4346..4793 */

/* ---- vertical blank / init (any core) ------------------------------------------------------ */
extern const uint16_t text_zsym[256];          /* level -> DC balanced symbol, <= 5 transitions */
void text_palette_syms(uint16_t sym[3][16], const uint8_t rgb[16][3]);        /*   447 clocks */
void text_build_table(uint32_t *ct, const uint16_t sym[3][16]);               /* 28976 */
void text_set_colour(uint32_t *ct, const uint16_t sym[3][16], uint32_t c);    /*  4033 */
void text_font_convert(uint8_t *dst, const uint8_t *src, int nchars);         /* 62253 / 256 chars */
void text_font_convert_inplace(uint8_t *font2k, uint8_t *work256);            /* 124782 */
void text_rev_table(uint8_t *t256);
#ifdef __cplusplus
}
#endif
#endif
