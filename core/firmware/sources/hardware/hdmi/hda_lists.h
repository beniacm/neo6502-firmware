// HDMI audio for PicoDVI at 640x480: the scanline DMA lists that send hda's island on every
// line (hires-lab/audio/NOTES.md, "PicoDVI's lists and interrupt"; dmalist.py there is the
// same table as data). No SDK in this file and hda_lists.c: the bench builds them
// (hires-lab/audio/test.py sends every line through these lists and decodes it as a sink does).
//
// PicoDVI (dvi_timing.c, BSD-3, Luke Wren) sends a line as a list of control blocks a lane,
// which the lane's control channel feeds to its data channel one by one: lane 0 front porch,
// sync, back porch (its end raises the interrupt), active; lanes 1 and 2 blanking, active.
// The lists here have the same blocks cut up around the island and, on a line of the picture,
// the video preamble and guard band:
//
//      lane 0      words   source                          lanes 1, 2  words   source
//      front porch   8     control, hsync off              island       26     hda.isl12[lane - 1]
//      island       18     hda.isl0                        control      49     control 00
//      sync         30     control, hsync on               video lead    5     preamble + guard band
//      back porch   23     control, hsync off                                  (vertical blank: control)
//      video guard   1     guard band (vertical blank:     active      320     as PicoDVI's
//                          control); its end raises the
//                          interrupt, when PicoDVI's does
//      active      320     as PicoDVI's
#ifndef HDA_LISTS_H
#define HDA_LISTS_H
#include <stdint.h>
#include "hda.h"
#ifdef __cplusplus
extern "C" {
#endif

// A control block: the four registers of a DMA channel, as PicoDVI's dma_cb_t.
typedef struct { const void *read_addr; void *write_addr; uint32_t transfer_count; uint32_t ctrl; } hda_cb;

typedef struct { hda_cb l0[4], l1[2], l2[2]; } hda_dvi_list;       // PicoDVI's struct dvi_scanline_dma_list
typedef struct { hda_cb l0[6], l1[4], l2[4]; } hda_list;           // a line with an island: 224 bytes

enum { HDA_LIST_SYNC, HDA_LIST_BLANK, HDA_LIST_ACTIVE, HDA_LIST_ERROR, HDA_LISTS };
#define HDA_L0_ACTIVE   5                                           // the blocks that send the picture
#define HDA_L12_ACTIVE  3
#define HDA_LANE_WORDS  320                                         // words of a lane's picture

// Makes the four lists from PicoDVI's own four (vertical sync, the rest of the vertical blank,
// a line of the picture, the red line that stands for a late one): every block gets the
// control word and the write address of the PicoDVI block of its kind, so the channels are
// set up exactly as PicoDVI sets them. Returns 0, or 1 if PicoDVI's lists are not those of
// 640x480 with two symbols a word (then nothing is to be used).
int hda_lists_build(hda_list out[HDA_LISTS], const hda_dvi_list *sync, const hda_dvi_list *blank,
                    const hda_dvi_list *active, const hda_dvi_list *error, const hda *s);

#ifdef __cplusplus
}
#endif
#endif
