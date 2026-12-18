// HDMI audio for PicoDVI at 640x480: one data island with one packet on every line.
// hda_line() runs once a line (DVI interrupt, from RAM) and writes the island of the next line
// into three buffers which the serialiser's DMA reads (hda_lists.h has the lists). From
// hires-lab/audio: NOTES.md there has the design, test.py tests these files in the bench.
#ifndef HDA_H
#define HDA_H
#include <stdint.h>
#include "hda_offsets.h"                // the options, and the structure's layout for hda_kernel.S
#ifdef __cplusplus
extern "C" {
#endif

#if HDA_STEREO
typedef uint32_t hda_sample;            // left | right << 16
#else
typedef int16_t hda_sample;             // sent as left and right
#endif

typedef struct hda {
	// state of the line routine (core 1)
	uint8_t  cycle;                     // line in the cycle of 63
	uint8_t  frame;                     // IEC 60958 frame of the next sample, 0..191
	uint8_t  info;                      // which InfoFrame was sent last (1: AVI)
	uint8_t  prime;                     // 0, or HDA_PRIME - 1 after the queue ran empty: it must
	                                    // hold more samples than this before one is taken
	volatile uint8_t rd;                // queue: next to read (core 1 writes it)
	volatile uint8_t wr;                // next to write (the producer writes it)
	uint16_t under;                     // times the queue ran empty
	uint32_t last;                      // the sample to repeat meanwhile, left | right << 16
	uint16_t over;                      // samples dropped because the queue was full (producer's)
	uint16_t spare;
	hda_sample queue[HDA_QUEUE];        // between the cores
	// tables, made by hda_init
	uint8_t  cstab[40];                 // channel status of frame f: bits of subpacket byte 6
	uint32_t hdr[5];                    // audio sample packet headers with their ECC
	uint32_t fixed[3][3];               // ACR, audio InfoFrame, AVI: header, subpacket 0 (2 words)
	uint32_t t0[2][9];                  // lane 0 by vsync level: 4 words by two header bits, the
	                                    // same for the island's first two pixels, the guard band
	uint32_t t12[16];                   // lanes 1, 2: word by 2 x 2 bits of subpackets 0 and 1
	uint32_t tacr[6];                   // the same when all four subpackets are equal (0, 1, 4, 5)
	uint8_t  ecc[HDA_ECC_SIZE];
	// what the DMA sends. Lane 0: guard band, 16 words of packet, guard band (36 pixels from the
	// start of the sync pulse). Lanes 1 and 2: the line's first 52 pixels: 4 words of control, 4
	// of preamble, guard band, packet, guard band.
	uint32_t isl0[18];
	uint32_t isl12[2][26];
} hda;

void hda_init(hda *s, unsigned hsync_level);            // tables and buffers (may be in flash)
void hda_line(hda *s, unsigned vsync_level);            // the island of one line (RAM; hda_kernel.S)
void hda_line_c(hda *s, unsigned vsync_level);          // the same in C (bench only)
void hda_null(hda *s, unsigned vsync_level);            // a null packet instead (hda_init's)

// The producer's side (core 0, the sound interrupt): one sample every 1/32000 s.
static inline void hda_push(hda *s, hda_sample v) {
	unsigned wr = s->wr, next = (wr + 1) & (HDA_QUEUE - 1);
	if (next == s->rd) { s->over++; return; }
	s->queue[wr] = v;
	s->wr = next;
}
#ifdef __cplusplus
}
#endif
#endif
