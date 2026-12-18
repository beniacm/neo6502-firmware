// ***************************************************************************************
//
//      hdmi_sound.c: sound over HDMI, the part that knows PicoDVI and the SDK. See
//      hdmi_sound.h, and hires-lab/audio/NOTES.md for the design.
//
//      PicoDVI itself is unchanged and does everything while the sound is off. While
//      it is on, the DMA interrupt has the handler below in place of PicoDVI's
//      (dvi_dma_irq_handler in dvi.c, BSD-3, Copyright (c) 2021 Luke Wren: this is a
//      copy of it that loads the lists with the island, and then makes the island of
//      the next line). Both work on the same struct dvi_inst, so that either can take
//      over from the other at any line; they are exchanged in the vertical blank.
//
//      Everything the handler runs and reads is in RAM.
//
// ***************************************************************************************

#include "pico.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/structs/scb.h"
#include "hardware/structs/systick.h"
#include "system/dvi_repeat.h"                                                  // (before dvi.h: the vertical repeat)
#include "dvi.h"
#include "dvi_timing.h"
#include "hda_lists.h"
#include "hdmi_sound.h"

static_assert(sizeof(hda_cb) == sizeof(dma_cb_t) && offsetof(hda_cb,ctrl) == offsetof(dma_cb_t,c),"hda_cb is not PicoDVI's dma_cb_t");
static_assert(offsetof(hda_cb,read_addr) == offsetof(dma_cb_t,read_addr) && offsetof(hda_cb,write_addr) == offsetof(dma_cb_t,write_addr) &&
			  offsetof(hda_cb,transfer_count) == offsetof(dma_cb_t,transfer_count),"hda_cb is not PicoDVI's dma_cb_t");
static_assert(sizeof(hda_dvi_list) == sizeof(struct dvi_scanline_dma_list) && offsetof(hda_dvi_list,l1) == offsetof(struct dvi_scanline_dma_list,l1) &&
			  offsetof(hda_dvi_list,l2) == offsetof(struct dvi_scanline_dma_list,l2),"hda_dvi_list is not PicoDVI's list");
static_assert(DVI_SYMBOLS_PER_WORD == 2 && !DVI_MONOCHROME_TMDS && N_TMDS_LANES == 3 && TMDS_SYNC_LANE == 0,"hda's lists are for this PicoDVI");

hda hdaState;                                                                   // Tables, queue, island (840 bytes)
volatile uint8_t hdmiSoundWanted = 0,hdmiSoundOn = 0;
uint32_t hdmiSoundIrqClocks = 0;

static hda_list hdaLists[HDA_LISTS];                                            // 896 bytes
static struct dvi_inst *hdaInst;
static irq_handler_t dviHandler = NULL;                                         // PicoDVI's
static bool hdaReady = false;

// ***************************************************************************************
//
//      The DMA interrupt while the sound is on: at the start of a line's picture, for
//      the next line. PicoDVI's handler, but for what is marked.
//
// ***************************************************************************************

static inline void __attribute__((always_inline)) _load_dma_op(const struct dvi_lane_dma_cfg dma_cfg[],hda_list *l) {
	for (int i = 0; i < N_TMDS_LANES; ++i) {
		dma_channel_config cfg = dma_channel_get_default_config(dma_cfg[i].chan_ctrl);
		channel_config_set_ring(&cfg, true, 4); // 16-byte write wrap
		channel_config_set_read_increment(&cfg, true);
		channel_config_set_write_increment(&cfg, true);
		dma_channel_configure(
			dma_cfg[i].chan_ctrl,
			&cfg,
			&dma_hw->ch[dma_cfg[i].chan_data],
			i == 0 ? l->l0 : i == 1 ? l->l1 : l->l2,                            // (the lists with the island)
			4, // Configure all 4 registers then halt until next CHAIN_TO
			false
		);
	}
}

static void __not_in_flash_func(hdmi_sound_irq)(void) {
#ifdef HIRES_STATS
	uint32_t t0 = systick_hw->cvr;
#endif
	struct dvi_inst *inst = hdaInst;
	dma_hw->ints1 = 1u << inst->dma_cfg[TMDS_SYNC_LANE].chan_data;

	dvi_timing_state_advance(inst->timing, &inst->timing_state);
	if (inst->tmds_buf_release && !queue_try_add_u32(&inst->q_tmds_free, &inst->tmds_buf_release))
		panic("TMDS free queue full in IRQ!");
	inst->tmds_buf_release = inst->tmds_buf_release_next;
	inst->tmds_buf_release_next = NULL;

	// Make sure all three channels have definitely loaded their last block
	// (should be within a few cycles of one another)
	for (int i = 0; i < N_TMDS_LANES; ++i) {
		while (dma_debug_hw->ch[inst->dma_cfg[i].chan_data].dbg_tcr != HDA_LANE_WORDS)
			tight_loop_contents();
	}

	uint32_t *tmdsbuf;
	while (inst->late_scanline_ctr > 0 && queue_try_remove_u32(&inst->q_tmds_valid, &tmdsbuf)) {
		// If we displayed this buffer then it would be in the wrong vertical
		// position on-screen. Just pass it back.
		queue_add_blocking_u32(&inst->q_tmds_free, &tmdsbuf);
		--inst->late_scanline_ctr;
	}

	if (inst->timing_state.v_state != DVI_STATE_ACTIVE) {
		// Don't care
		tmdsbuf = NULL;
	}
	else if (queue_try_peek_u32(&inst->q_tmds_valid, &tmdsbuf)) {
		if (inst->timing_state.v_ctr % DVI_VERTICAL_REPEAT == DVI_VERTICAL_REPEAT - 1) {
			queue_remove_blocking_u32(&inst->q_tmds_valid, &tmdsbuf);
			inst->tmds_buf_release_next = tmdsbuf;
		}
	}
	else {
		// No valid scanline was ready (generates solid red scanline)
		tmdsbuf = NULL;
		if (inst->timing_state.v_ctr % DVI_VERTICAL_REPEAT == DVI_VERTICAL_REPEAT - 1)
			++inst->late_scanline_ctr;
	}

	switch (inst->timing_state.v_state) {
		case DVI_STATE_ACTIVE:
			if (tmdsbuf) {
				hda_list *l = &hdaLists[HDA_LIST_ACTIVE];                       // (dvi_update_scanline_data_dma)
				l->l0[HDA_L0_ACTIVE].read_addr = tmdsbuf;
				l->l1[HDA_L12_ACTIVE].read_addr = tmdsbuf + HDA_LANE_WORDS;
				l->l2[HDA_L12_ACTIVE].read_addr = tmdsbuf + 2 * HDA_LANE_WORDS;
				_load_dma_op(inst->dma_cfg, l);
			}
			else {
				_load_dma_op(inst->dma_cfg, &hdaLists[HDA_LIST_ERROR]);
			}
			break;                                                              // (no scanline callback: the firmware
		case DVI_STATE_SYNC:                                                    // has none)
			_load_dma_op(inst->dma_cfg, &hdaLists[HDA_LIST_SYNC]);
			break;
		default:
			_load_dma_op(inst->dma_cfg, &hdaLists[HDA_LIST_BLANK]);
			break;
	}

	// The island of that line (it is sent 6240 clocks from here at the earliest; the one of
	// this line has been sent). Vertical sync is low on its two lines.
	hda_line(&hdaState,inst->timing_state.v_state != DVI_STATE_SYNC);
#ifdef HIRES_STATS
	uint32_t t = (t0 - systick_hw->cvr) & 0xFFFFFF;
	if (t > hdmiSoundIrqClocks) hdmiSoundIrqClocks = t;
#endif
}

// ***************************************************************************************
//
//      Once: the tables and the lists (after dvi_init, which makes PicoDVI's lists),
//      and PicoDVI's handler (after dvi_register_irqs_this_core, on that core).
//
// ***************************************************************************************

void HDMISoundInit(struct dvi_inst *inst) {
	const struct dvi_timing *t = inst->timing;
	hdaInst = inst;
	hdaReady = false;
	hda_init(&hdaState,t->h_sync_polarity);                                     // (hsync's level in its pulse)
	if (t->h_front_porch != 16 || t->h_sync_width != 96 || t->h_back_porch != 48 || t->h_active_pixels != 640 ||
		t->h_sync_polarity || t->v_sync_polarity) return;                       // Not the line hda is made for
	if (hda_lists_build(hdaLists,(const hda_dvi_list *)&inst->dma_list_vblank_sync,(const hda_dvi_list *)&inst->dma_list_vblank_nosync,
						(const hda_dvi_list *)&inst->dma_list_active,(const hda_dvi_list *)&inst->dma_list_error,&hdaState) != 0) return;
	hdaReady = true;
}

void HDMISoundIrqs(void) {
	dviHandler = irq_get_vtable_handler(DMA_IRQ_1);
}

// ***************************************************************************************
//
//      Ask for it (any core); it changes at the next vertical blank.
//
// ***************************************************************************************

bool HDMISoundRequest(bool on) {
	if (!hdaReady) on = false;
	hdmiSoundWanted = on;
	return on;
}

// ***************************************************************************************
//
//      The switch: the handler of the DMA interrupt is exchanged, which is one word
//      of the vector table (in RAM; core 0 does not have this interrupt enabled). The
//      next interrupt then loads the other kind of list for the line after it; the
//      line being sent ends as it began. Called with the interrupts off.
//
// ***************************************************************************************

void __not_in_flash_func(HDMISoundSwitch)(void) {
	bool on = hdmiSoundWanted != 0;
	if (on == (hdmiSoundOn != 0) || dviHandler == NULL || !hdaReady) return;
	irq_handler_t *vector = (irq_handler_t *)scb_hw->vtor + VTABLE_FIRST_IRQ + DMA_IRQ_1;
	if (on) {
		hdaState.rd = hdaState.wr;                                              // The queue empty: the first samples
		hdaState.prime = HDA_PRIME - 1;                                         // are silence until some have come
		hdaState.last = 0;
		*vector = hdmi_sound_irq;
	} else {
		*vector = dviHandler;
	}
	hdmiSoundOn = on;
}
