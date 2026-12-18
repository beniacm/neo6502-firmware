// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      sound.cpp
//      Authors :   Paul Robson (paul@robsons.org.uk)
//      Date :      7th August 2024
//      Reviewed :  No
//      Purpose :   PWM Audio support for Neo6502
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include "stdlib.h"
#include "hardware/pwm.h"
#include "dvi.h"
#include "system/dvi_video.h"
#include "hdmi/hdmi_sound.h"

#define AUDIO_PIN 	(20) 					// Beeper pin.

//
//      The PWM counts the system clock / SAMPLE_DIVIDER from 0 to SAMPLE_WRAP and has an
//      interrupt, and a sample, each time round: 252 MHz / 25 / 315 = 32000 a second
//      exactly. That is a rate HDMI has, and 64 samples for every 63 lines of the
//      picture (31500 lines a second from the same clock): sound over HDMI takes these
//      samples as they are, with nothing to be resampled and no drift (hdmi/).
//
#define SAMPLE_DIVIDER (25)                 // Divider, affects the interrupts / second of the PWM sample output
#define SAMPLE_WRAP (314)                   // The counter's top: 315 levels

static int sampleFrequency = -1;

// ***************************************************************************************
//
//      Function that returns the sample rate in Hz of the implementeing hardware
//
// ***************************************************************************************

int SNDGetSampleFrequency(void) {
    if (sampleFrequency < 0) {
        sampleFrequency = DVI_TIMING.bit_clk_khz * 1000 / SAMPLE_DIVIDER / (SAMPLE_WRAP+1);
    }
    return sampleFrequency;
}

// ***************************************************************************************
//
//                                  Interrupt Handler
//
// ***************************************************************************************

static volatile int buzzerMask = -1;                                            // 0: the audio pin is silent

void pwm_interrupt_handler() {
    pwm_clear_irq(pwm_gpio_to_slice_num(AUDIO_PIN));    
    int sample = SNDGetNextSample();                                            // -127 .. 127
    pwm_set_gpio_level(AUDIO_PIN,(SAMPLE_WRAP+2)/2 + (((sample & buzzerMask) * (SAMPLE_WRAP+1)) >> 8));    // 1 .. 314 of 315
    HDMISoundSample(sample * 256);                                              // The same over HDMI, if it is on
}

// ***************************************************************************************
//
//      Sound over HDMI: 0 off (a plain DVI signal), 1 on, anything else leaves it. It
//      changes at the next frame. Returns what it is set to, and in report (6 bytes,
//      three words): the times the samples ran out, the samples that were dropped, and
//      the DVI interrupt's longest time in clocks (HIRES_STATS builds).
//
// ***************************************************************************************

uint8_t SNDHdmiSound(uint8_t request,uint8_t *report) {
    if (request <= 1) HDMISoundRequest(request != 0);
    uint16_t v[3] = { hdaState.under,hdaState.over,(uint16_t)(hdmiSoundIrqClocks > 0xFFFF ? 0xFFFF : hdmiSoundIrqClocks) };
    for (int i = 0;i < 3;i++) { report[2*i] = v[i] & 0xFF;report[2*i+1] = v[i] >> 8; }
    return hdmiSoundWanted;
}

// ***************************************************************************************
//
//      The audio socket and the buzzer: 0 off (the pin stays at its middle level, the
//      notes go on and HDMI sound is not changed), 1 on, anything else leaves it.
//      Returns what it is set to.
//
// ***************************************************************************************

uint8_t SNDBuzzer(uint8_t request) {
    if (request <= 1) buzzerMask = request ? -1 : 0;
    return buzzerMask != 0;
}

// ***************************************************************************************
//
//				Initialise sound channel, return # of supported channels
//
// ***************************************************************************************

void SNDInitialise(void) {
    gpio_set_function(AUDIO_PIN, GPIO_FUNC_PWM);
    int audio_pin_slice = pwm_gpio_to_slice_num(AUDIO_PIN);
    // Setup PWM interrupt to fire when PWM cycle is complete
    pwm_clear_irq(audio_pin_slice);
    // set the handle function above
    irq_set_exclusive_handler(PWM_IRQ_WRAP, pwm_interrupt_handler); 
    irq_set_enabled(PWM_IRQ_WRAP, true);
    // Setup PWM for audio output
    pwm_config config = pwm_get_default_config();
    pwm_config_set_clkdiv(&config, SAMPLE_DIVIDER); 
    pwm_config_set_wrap(&config, SAMPLE_WRAP); 
    pwm_init(audio_pin_slice, &config, true);
    //
    pwm_set_gpio_level(AUDIO_PIN, 0);
    pwm_set_irq_enabled(audio_pin_slice, true);
}


// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//
// ***************************************************************************************
