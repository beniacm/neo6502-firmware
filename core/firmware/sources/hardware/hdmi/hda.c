// HDMI audio for PicoDVI at 640x480: see hda.h (from hires-lab/audio, where NOTES.md has the
// design and the measurements). hda_init: once, in flash. The line routine is hda_kernel.S's
// hda_line; hda_line_c is the same in C, for the bench only (HDA_BENCH: hires-lab/audio/test.py
// compares the two word for word).
#include "hda.h"
#include <stddef.h>

#define AT(field, offset) _Static_assert(offsetof(hda, field) == (offset), "hda_offsets.h: " #field)
AT(cycle, HDA_O_CYCLE); AT(frame, HDA_O_FRAME); AT(info, HDA_O_INFO); AT(prime, HDA_O_PRIME); AT(rd, HDA_O_RD);
AT(wr, HDA_O_WR); AT(under, HDA_O_UNDER); AT(last, HDA_O_LAST); AT(over, HDA_O_OVER); AT(queue, HDA_O_QUEUE);
AT(cstab, HDA_O_CSTAB); AT(hdr, HDA_O_HDR); AT(fixed, HDA_O_FIXED); AT(t0, HDA_O_T0); AT(t12, HDA_O_T12);
AT(tacr, HDA_O_TACR); AT(ecc, HDA_O_ECC); AT(isl0, HDA_O_ISL0); AT(isl12, HDA_O_ISL12);
_Static_assert(sizeof(hda) == HDA_SIZE, "hda_offsets.h: size");

#ifndef HDA_RAM
#define HDA_RAM __attribute__((section(".time_critical.hda")))
#endif

// ------------------------------------------------------------------------------------ setup
static const uint16_t terc4[16] = {
	0x29c, 0x263, 0x2e4, 0x2e2, 0x171, 0x11e, 0x18e, 0x13c,
	0x2cc, 0x139, 0x19c, 0x2c6, 0x28e, 0x271, 0x163, 0x2c3
};
#define CTRL_00   0x354u
#define CTRL_01   0x0abu
#define GUARD12   0x133u                                // data island guard band, lanes 1 and 2
#define TWICE(x)  ((x) | (x) << 10)
#define HDA_N     4096u                                 // 128 * 32000 = 25200000 * N / CTS
#define HDA_CTS   25200u

static unsigned ecc_step(unsigned e, unsigned byte, int bits) {
	for (int i = 0; i < bits; i++) {
		unsigned fb = (e ^ (byte >> i)) & 1;
		e >>= 1;
		if (fb) e ^= 0x83;
	}
	return e;
}

static uint32_t with_ecc(uint32_t x, int bytes, unsigned e) {   // ECC over the low bytes, put on top
	for (int i = 0; i < bytes; i++) e = ecc_step(e, x >> (8 * i) & 255, 8);
	return e;
}

static void fixed_packet(uint32_t *p, uint32_t h, const uint8_t *sb) {
	p[0] = h | with_ecc(h, 3, 0) << 24;
	uint32_t lo = sb[0] | sb[1] << 8 | sb[2] << 16 | (uint32_t)sb[3] << 24;
	uint32_t hi = sb[4] | sb[5] << 8 | sb[6] << 16;
	p[1] = lo;
	p[2] = hi | with_ecc(hi, 3, with_ecc(lo, 4, 0)) << 24;
}

static void infoframe(uint32_t *p, unsigned type, unsigned version, unsigned length, uint8_t *pb) {
	unsigned sum = type + version + length;
	for (int i = 1; i < 7; i++) sum += pb[i];           // (everything after PB6 is 0 in both frames)
	pb[0] = (uint8_t)-sum;
	fixed_packet(p, type | version << 8 | length << 16, pb);
}

void hda_init(hda *s, unsigned hs) {
	for (unsigned i = 0; i < sizeof(*s); i++) ((uint8_t *)s)[i] = 0;
	// lane 0: D0 hsync (constant in the island), D1 vsync, D2 the header's bit, D3 1 but for the
	// island's first packet pixel
	for (unsigned v = 0; v < 2; v++) {
		unsigned base = hs | v << 1;
		for (unsigned i = 0; i < 4; i++) {
			unsigned first = base | (i & 1) << 2, second = base | (i >> 1) << 2 | 8;
			s->t0[v][i] = terc4[first | 8] | terc4[second] << 10;
			s->t0[v][4 + i] = terc4[first] | terc4[second] << 10;
		}
		s->t0[v][8] = TWICE(terc4[base | 0xC]);
	}
	// lanes 1 and 2: index bit 0 subpacket 0's bit, bit 1 subpacket 1's (first pixel), bits 2, 3
	// the same of the second pixel
	for (unsigned i = 0; i < 16; i++) s->t12[i] = terc4[i & 3] | terc4[i >> 2] << 10;
	for (unsigned i = 0; i < 6; i++) s->tacr[i] = terc4[i & 1 ? 15 : 0] | terc4[i & 4 ? 15 : 0] << 10;
	// audio sample packet headers: one sample, one starting a block, two, two with the first or
	// the second starting a block
	static const uint8_t present[5] = { 1, 1, 3, 3, 3 }, start[5] = { 0, 1, 0, 1, 2 };
	for (unsigned i = 0; i < 5; i++) {
		uint32_t h = 2 | present[i] << 8 | start[i] << 20;
		s->hdr[i] = h | with_ecc(h, 3, 0) << 24;
	}
	uint8_t acr[7] = { 0, HDA_CTS >> 16 & 15, HDA_CTS >> 8 & 255, HDA_CTS & 255, HDA_N >> 16 & 15, HDA_N >> 8 & 255, HDA_N & 255 };
	fixed_packet(s->fixed[0], 1, acr);
	// AVI: RGB, active format valid, underscan; 4:3, format as the picture; IT content, default
	// quantisation (full range for VIC 1); VIC 1
	uint8_t avi[7] = { 0, 0x12, 0x18, 0x80, 1, 0, 0 };
	infoframe(s->fixed[2], 0x82, 2, 13, avi);
	// Audio: 2 channels, everything else "refer to stream header", front left and right
	uint8_t aif[7] = { 0, 1, 0, 0, 0, 0, 0 };
	infoframe(s->fixed[1], 0x84, 1, 10, aif);
	// channel status: consumer, PCM, no copyright asserted (byte 0 = 0x04), category 0, channel 1
	// left, 2 right (bits 20, 21), 32 kHz (byte 3 = 3), 16 bits of 20 (byte 4 = 2). A channel's
	// bit goes to its C bit and toggles its parity bit.
	static const uint8_t cs[5] = { 0x04, 0x00, 0x00, 0x03, 0x02 };
	for (unsigned f = 0; f < 40; f++) {
		unsigned bit = cs[f >> 3] >> (f & 7) & 1;
		s->cstab[f] = (bit | (f == 20)) * 0x0C | (bit | (f == 21)) * 0xC0;
	}
	for (unsigned i = 0; i < sizeof(s->ecc); i++) s->ecc[i] = ecc_step(i, 0, HDA_ECC256 ? 8 : 4);
	// the buffers: control, preamble (CTL0 and CTL2 high), guard bands; a null packet to begin with
	for (unsigned l = 0; l < 2; l++) {
		for (unsigned i = 0; i < 4; i++) { s->isl12[l][i] = TWICE(CTRL_00); s->isl12[l][4 + i] = TWICE(CTRL_01); }
		s->isl12[l][8] = s->isl12[l][25] = TWICE(GUARD12);
	}
	hda_null(s, 1);
	s->prime = HDA_PRIME - 1;
}

// ------------------------------------------------------------------------------------ a line
static inline __attribute__((always_inline)) void expand(hda *s, const uint32_t *t0, const uint32_t *tab,
                                                         uint32_t h, const uint32_t *m) {
	uint32_t *d = s->isl0;
	d[0] = d[17] = t0[8];
	d[1] = t0[4 + (h & 3)];
	for (unsigned i = 1; i < 16; i++) d[1 + i] = t0[h >> (2 * i) & 3];
	for (unsigned l = 0; l < 2; l++) {
		d = s->isl12[l] + 9;
		uint32_t x = m[l], y = m[2 + l];
		for (unsigned i = 0; i < 8; i++) { d[i] = tab[x >> (4 * i) & 15]; d[8 + i] = tab[y >> (4 * i) & 15]; }
	}
}

void hda_null(hda *s, unsigned vs) {
	static const uint32_t zero[4] = { 0, 0, 0, 0 };
	expand(s, s->t0[vs], s->t12, 0, zero);
}

#ifdef HDA_BENCH
// The next sample as left | right << 16; the last one again while the queue is empty and, after
// that, until it has HDA_PRIME samples.
static inline __attribute__((always_inline)) uint32_t pop(hda *s) {
	unsigned rd = s->rd, n = (s->wr - rd) & (HDA_QUEUE - 1);
	if (n <= s->prime) {
		if (!s->prime) { s->prime = HDA_PRIME - 1; s->under++; }
		return s->last;
	}
	s->prime = 0;
	s->rd = (rd + 1) & (HDA_QUEUE - 1);
#if HDA_STEREO
	return s->last = s->queue[rd];
#else
	return s->last = (uint16_t)s->queue[rd] * 0x10001u;
#endif
}

#if HDA_ECC256
#define ECC(e, byte) (e) = ecc[(e) ^ (byte)]
#else
#define ECC(e, byte) do { unsigned x_ = (e) ^ (byte), t_ = ecc[x_ & 15]; (e) = (t_ >> 4) ^ ecc[((x_ >> 4) ^ t_) & 15]; } while (0)
#endif

// One sample as a subpacket: bytes 0, left low, left high, 0, right low, right high, flags, ECC.
static inline __attribute__((always_inline)) void subpacket(hda *s, unsigned f, uint32_t *lo, uint32_t *hi) {
	const uint8_t *ecc = s->ecc;
	uint32_t w = pop(s), l = w & 0xffff, r = w >> 16;
	uint32_t p = w ^ w >> 8;                            // parities of both halves in bits 0 and 16
	p ^= p >> 4; p ^= p >> 2; p ^= p >> 1;
	unsigned sb6 = ((p & 1) << 3 | (p >> 9 & 0x80)) ^ (HDA_VALID * 0x99);
	if (f < 40) sb6 ^= s->cstab[f];
	unsigned e = 0;                                     // (byte 0 is 0 and leaves it 0)
	ECC(e, l & 255); ECC(e, l >> 8); ECC(e, 0); ECC(e, r & 255); ECC(e, r >> 8); ECC(e, sb6);
	*lo = l << 8;
	*hi = r | sb6 << 16 | e << 24;
}

HDA_RAM void hda_line_c(hda *s, unsigned vs) {
	const uint32_t M = 0x55555555;
	const uint32_t *tab = s->t12;
	uint32_t h, a0, a1, m[4];
	unsigned c = s->cycle;
	s->cycle = c == 62 ? 0 : c + 1;
	if ((c & 15) == 0 && c != 48) {                     // lines 0 and 32: clock regeneration, 16: an InfoFrame
		const uint32_t *p = s->fixed[0];
		if (c == 16) p = s->fixed[1 + (s->info ^= 1)];
		else tab = s->tacr;
		h = p[0]; a0 = p[1]; a1 = p[2];
		m[0] = a0 & M; m[1] = a0 >> 1 & M; m[2] = a1 & M; m[3] = a1 >> 1 & M;
	} else {
		unsigned f = s->frame, k = f == 0;
		subpacket(s, f, &a0, &a1);
		f = f == 191 ? 0 : f + 1;
		m[0] = a0 & M; m[1] = a0 >> 1 & M; m[2] = a1 & M; m[3] = a1 >> 1 & M;
		if ((c & 15) == 1) {                            // the line after: two samples
			uint32_t b0, b1;
			k += f == 0 ? 4 : 2;
			subpacket(s, f, &b0, &b1);
			f = f == 191 ? 0 : f + 1;
			m[0] |= (b0 & M) << 1; m[1] |= b0 & ~M; m[2] |= (b1 & M) << 1; m[3] |= b1 & ~M;
		}
		s->frame = f;
		h = s->hdr[k];
	}
	expand(s, s->t0[vs], tab, h, m);
}
#endif
