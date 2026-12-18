// HDMI audio for PicoDVI at 640x480: the scanline DMA lists. See hda_lists.h.
#include "hda_lists.h"

#define TWICE(x)    ((x) | (x) << 10)
#define CTRL_00     0x354u
#define CTRL_01     0x0abu
#define RAMCONST(n) __attribute__((section(".time_critical.hda_" #n)))  // The DMA reads them

// The end of the blanking before a line of the picture. Lanes 1 and 2: 8 pixels of video
// preamble (CTL0 high: control 01 on lane 1, 00 on lane 2) and 2 of guard band; lane 0, which
// goes on with the syncs meanwhile: the guard band.
const uint32_t RAMCONST(lead) hda_video_lead[2][5] = {
	{ TWICE(CTRL_01), TWICE(CTRL_01), TWICE(CTRL_01), TWICE(CTRL_01), TWICE(0x133u) },
	{ TWICE(CTRL_00), TWICE(CTRL_00), TWICE(CTRL_00), TWICE(CTRL_00), TWICE(0x2ccu) }
};
const uint32_t RAMCONST(guard) hda_video_guard0 = TWICE(0x2ccu);

static void block(hda_cb *d, const hda_cb *like, const void *from, uint32_t count) {
	d->read_addr = from;d->write_addr = like->write_addr;
	d->transfer_count = count;d->ctrl = like->ctrl;
}

int hda_lists_build(hda_list out[HDA_LISTS], const hda_dvi_list *sync, const hda_dvi_list *blank,
                    const hda_dvi_list *active, const hda_dvi_list *error, const hda *s) {
	const hda_dvi_list *src[HDA_LISTS];
	src[HDA_LIST_SYNC] = sync;src[HDA_LIST_BLANK] = blank;src[HDA_LIST_ACTIVE] = active;src[HDA_LIST_ERROR] = error;
	for (int k = 0;k < HDA_LISTS;k++) {
		const hda_dvi_list *p = src[k];
		if (p->l0[0].transfer_count != 8 || p->l0[1].transfer_count != 48 || p->l0[2].transfer_count != 24 ||
			p->l0[3].transfer_count != HDA_LANE_WORDS || p->l1[0].transfer_count != 80 || p->l2[0].transfer_count != 80 ||
			p->l1[1].transfer_count != HDA_LANE_WORDS || p->l2[1].transfer_count != HDA_LANE_WORDS) return 1;
	}
	for (int k = 0;k < HDA_LISTS;k++) {
		const hda_dvi_list *p = src[k];
		hda_list *o = &out[k];
		int picture = (k == HDA_LIST_ACTIVE || k == HDA_LIST_ERROR);
		// Lane 0. A block that repeats one word has the control word of PicoDVI's front porch,
		// one that reads on that of its picture (active->l0[3]), the one whose end raises the
		// interrupt that of its back porch.
		block(&o->l0[0],&p->l0[0],p->l0[0].read_addr,8);
		block(&o->l0[1],&active->l0[3],s->isl0,18);
		block(&o->l0[2],&p->l0[1],p->l0[1].read_addr,48 - 18);
		block(&o->l0[3],&p->l0[0],p->l0[2].read_addr,24 - 1);
		block(&o->l0[4],&p->l0[2],picture ? (const void *)&hda_video_guard0 : p->l0[2].read_addr,1);
		o->l0[HDA_L0_ACTIVE] = p->l0[3];
		// Lanes 1 and 2
		for (int l = 0;l < 2;l++) {
			const hda_cb *q = l ? p->l2 : p->l1,*plain = l ? &active->l2[1] : &active->l1[1];
			hda_cb *d = l ? o->l2 : o->l1;
			block(&d[0],plain,s->isl12[l],26);
			block(&d[1],&q[0],q[0].read_addr,80 - 26 - 5);
			if (picture) block(&d[2],plain,hda_video_lead[l],5);
			else block(&d[2],&q[0],q[0].read_addr,5);
			d[HDA_L12_ACTIVE] = q[1];
		}
	}
	return 0;
}
