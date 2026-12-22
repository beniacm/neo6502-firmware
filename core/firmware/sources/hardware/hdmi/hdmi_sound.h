// ***************************************************************************************
//
//      hdmi_sound.h: sound over HDMI (640x480 through PicoDVI). Off, the signal is
//      plain DVI from PicoDVI's own scanline lists and interrupt handler, as it always
//      was. On, every line carries a data island with one packet (hda.h: audio samples,
//      clock regeneration, InfoFrames) from lists and a handler of the firmware's own
//      (hda_lists.h, hdmi_sound.c). Core 1 switches, in the vertical blank.
//
//      The samples are those of the PWM output: its interrupt (core 0, 32000 a second,
//      which is 64 for every 63 lines) puts them in hda's queue, the DVI interrupt
//      (core 1) takes them out.
//
// ***************************************************************************************

#ifndef HDMI_SOUND_H
#define HDMI_SOUND_H
#include <stdint.h>
#include <stdbool.h>
#if !defined(NEO_HDMI_SOUND) || NEO_HDMI_SOUND
#include "hda.h"
#endif
#ifdef __cplusplus
extern "C" {
#endif

#if !defined(NEO_HDMI_SOUND) || NEO_HDMI_SOUND
struct dvi_inst;

extern hda hdaState;
extern volatile uint8_t hdmiSoundWanted;                                        // What was asked for (any core)
extern volatile uint8_t hdmiSoundOn;                                            // What is sent (core 1 writes it)
extern uint32_t hdmiSoundIrqClocks;                                             // HIRES_STATS: the handler's longest

void HDMISoundInit(struct dvi_inst *inst);                                      // Once, after dvi_init
void HDMISoundIrqs(void);                                                       // Once, on the core that has the DVI
                                                                                // interrupt, when it is registered
void HDMISoundSwitch(void);                                                     // That core, in the vertical blank,
                                                                                // interrupts off: as wanted from the
                                                                                // next line on
bool HDMISoundRequest(bool on);                                                 // Any core: ask; false = cannot be on

//
//      The sound interrupt's sample: left in the low word, right in the high one, signed.
//
static inline void HDMISoundSample(uint32_t sample) {
	if (hdmiSoundOn) hda_push(&hdaState,(hda_sample)sample);
}

#else                                                                           // Built without it (NEO_HDMI_SOUND=0):
struct dvi_inst;                                                                // never on, the API says it cannot be
static const uint8_t hdmiSoundWanted = 0,hdmiSoundOn = 0;
static inline void HDMISoundInit(struct dvi_inst *inst) { (void)inst; }
static inline void HDMISoundIrqs(void) { }
static inline void HDMISoundSwitch(void) { }
static inline bool HDMISoundRequest(bool on) { (void)on;return false; }
static inline void HDMISoundSample(uint32_t sample) { (void)sample; }
#endif
#ifdef __cplusplus
}
#endif
#endif
