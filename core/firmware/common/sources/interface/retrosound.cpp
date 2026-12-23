// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      retrosound.cpp
//      Purpose :   Retro sound and the frame interrupt
//
//      Retro sound is a one bit voice, as old machines made sound: the PET
//      shifted a byte pattern out of its VIA, or flipped the speaker bit from
//      code. It is driven by a block of registers in 6502 memory, read by the
//      audio code at every sample, so a program only stores into memory:
//
//          +0      mode: 0 silent, 1 pattern, 2 stream
//          +1      pattern: shifted out top bit first, round and round
//          +2,3    pattern bit time, microseconds
//          +4,5    stream address: the next byte, top bit first
//          +6,7    stream bytes left: silent at 0. Set it to 0 before
//                  changing the address, then set it.
//          +8,9    stream bit time, microseconds. The stream clock runs
//                  whenever this is non-zero, in every mode, playing the
//                  stream only in mode 2.
//          +10,11  stream clock: one more every stream bit time
//          +12     volume, 0-127
//
//      The audio code writes +4..+7 and +10,11 back.
//
//      The frame interrupt pulls the 6502's IRQ line low at each video frame,
//      until the program writes 0 to the control port. Up to 8 frames are
//      kept while the 6502 is held up, so none is lost.
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"

#ifdef PICO
#define TIMECRITICAL(x) __time_critical_func(x)
#else
#define TIMECRITICAL(x) x
#endif
#if defined(PICO) && !NEO_SOUND_IN_FLASH  										// The sample code (core 0's sound
#define SAMPLEFUNC(x) __time_critical_func(x)  									// interrupt), see sndcreator.cpp
#else
#define SAMPLEFUNC(x) x
#endif

#define RSD_REGS        (13)
#define RSD_MIN_BIT     (4)                                                 // Shortest bit, us

static uint16_t rsdRegisters = 0;                                           // 0 = off
static int32_t sampleTime;                                                  // Sample length, 1/256 us

static uint8_t patByte,patBit,patOut;                                       // Pattern voice
static int32_t patLeft;
static uint8_t strBit,strOut;                                               // Stream voice
static int32_t strLeft;
static int32_t dcLevel;                                                     // DC blocker, x256

// ***************************************************************************************
//
//                      Set the registers' address, 0 for off
//
// ***************************************************************************************

uint8_t RSDSetRegisters(uint16_t address) {
    if (address > 0x10000 - RSD_REGS) return 1;
    rsdRegisters = 0;                                                       // Off while it changes
    patByte = patBit = patOut = strBit = strOut = 0;
    patLeft = strLeft = dcLevel = 0;
    sampleTime = (int32_t)(1000000LL * 256 / SNDGetSampleFrequency());
    rsdRegisters = address;
    return 0;
}

void RSDReset(void) {
    rsdRegisters = 0;
}

static inline uint16_t _RSDGet16(uint8_t *p) {
    return p[0] | (p[1] << 8);
}

static inline void _RSDSet16(uint8_t *p,uint16_t n) {
    p[0] = n & 0xFF;p[1] = n >> 8;
}

static inline int32_t _RSDBitTime(uint8_t *p) {
    int32_t t = _RSDGet16(p);
    if (t != 0 && t < RSD_MIN_BIT) t = RSD_MIN_BIT;
    return t << 8;
}

//
//      The stream's next bit: the clock ticks, and the data moves on if there is any.
//
static uint8_t SAMPLEFUNC(_RSDNextStreamBit)(uint8_t *r) {
    _RSDSet16(r+10,_RSDGet16(r+10)+1);
    uint16_t left = _RSDGet16(r+6);
    if (left == 0) { strBit = 0;return 0; }
    uint16_t address = _RSDGet16(r+4);
    uint8_t bit = (cpuMemory[address] >> (7 - strBit)) & 1;
    if (++strBit == 8) {
        strBit = 0;
        _RSDSet16(r+4,address+1);
        _RSDSet16(r+6,left-1);
    }
    return bit;
}

// ***************************************************************************************
//
//      The next sample, -127..127. Each voice is the time it spent high during the
//      sample, so pitches near the sample rate do not alias badly.
//
// ***************************************************************************************

static int __attribute__((noinline)) SAMPLEFUNC(_RSDSample)(uint8_t *r) {
    uint8_t mode = r[0];

    int32_t strHigh = 0;                                                    // The stream clock runs always
    int32_t strTime = _RSDBitTime(r+8);
    if (strTime != 0) {
        int32_t t = sampleTime;
        while (t > 0) {
            if (strLeft <= 0) { strLeft += strTime;strOut = _RSDNextStreamBit(r); }
            int32_t step = (strLeft < t) ? strLeft : t;
            if (strOut) strHigh += step;
            strLeft -= step;t -= step;
        }
    }

    int32_t patHigh = 0;
    int32_t patTime = _RSDBitTime(r+2);
    if (mode == 1 && patTime != 0) {
        if (r[1] != patByte) {                                              // New pattern: start again
            patByte = r[1];patBit = 0;patLeft = 0;
        }
        int32_t t = sampleTime;
        while (t > 0) {
            if (patLeft <= 0) {
                patLeft += patTime;
                patOut = (patByte >> (7 - patBit)) & 1;
                patBit = (patBit + 1) & 7;
            }
            int32_t step = (patLeft < t) ? patLeft : t;
            if (patOut) patHigh += step;
            patLeft -= step;t -= step;
        }
    } else {
        patLeft = 0;
    }

    int32_t x = 0;                                                          // -volume .. volume
    int32_t volume = r[12] & 0x7F;
    if (mode == 1 || mode == 2) {
        int32_t high = (mode == 1) ? patHigh : strHigh;
        x = (2 * high - sampleTime) * volume / sampleTime;
    }
    dcLevel += (x * 256 - dcLevel) >> 8;                                   // Speakers do not pass DC
    return x - (dcLevel >> 8);
}

int SAMPLEFUNC(RSDGetSample)(void) {                                        // (off: asked before the work saves
    if (rsdRegisters == 0) return 0;                                        // its registers, every sample)
    return _RSDSample(cpuMemory + rsdRegisters);
}

// ***************************************************************************************
//
//                                  Frame interrupt
//
// ***************************************************************************************

static volatile bool irqEnabled = false;
static volatile uint16_t irqFrames = 0;                                     // Written at the frame only
static volatile uint16_t irqAcks = 0;                                       // Written by the 6502's side

void IRQSetFrameInterrupt(bool on) {
    irqEnabled = false;
    irqAcks = irqFrames;
    CPUSetIRQLine(false);
    irqEnabled = on;
}

void TIMECRITICAL(IRQFrameTick)(void) {
    if (!irqEnabled) return;
    if ((uint16_t)(irqFrames - irqAcks) < 8) irqFrames = irqFrames + 1;
    CPUSetIRQLine(true);
}

void TIMECRITICAL(IRQAcknowledge)(void) {
    if (irqFrames != irqAcks) irqAcks = irqAcks + 1;
    CPUSetIRQLine(irqEnabled && irqFrames != irqAcks);
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//
// ***************************************************************************************
