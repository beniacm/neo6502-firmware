// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      sndcreator.cpp
//      Authors :   Paul Robson (paul@robsons.org.uk)
//      Date :      7th August 2024
//      Reviewed :  No
//      Purpose :   Waveform generator, default sound system.
//
// ***************************************************************************************
// ***************************************************************************************
//
//      Eight voices, mixed in stereo at the hardware's sample rate. A voice is a pulse
//      of any width, a triangle, a sawtooth, noise, or 8 bit samples from any memory,
//      with an envelope in the SID's manner (attack, decay, sustain, release), vibrato,
//      an arpeggio, a pitch sweep and a moving pulse width. A voice is described by an
//      instrument, 16 bytes (28 with samples), which is read when a note starts:
//
//          +0      wave: 0 pulse, 1 noise, 2 triangle, 3 sawtooth, 4 samples
//          +1      attack (high nibble) and decay (low), the SID's sixteen times each:
//                  attack 2, 8, 16, 24, 38, 56, 68, 80, 100, 250, 500, 800 ms, 1, 3, 5,
//                  8 s; decay and release three times as long
//          +2      sustain level (high nibble, 15 is full) and release (low)
//          +3      pulse width, 1..255 of 256 (0 or 128: a square wave)
//          +4,5    pulse width swing, 0..127, and how fast, in 1/16 Hz
//          +6,7,8  vibrato: depth in 1/16 semitone, speed in 1/4 Hz, delay in 10 ms
//          +9,10   arpeggio: two nibbles, the semitones above the note of the second
//                  and third step (0: none), and the time of a step in ms (0: 20)
//          +11,12  pitch sweep, signed, in 1/16 semitone a second
//          +13     pan, signed: -128 left, 0 the middle, 127 right
//          +14     loudness, 1..255 (0: 255)
//          +15     0
//      and for samples (signed bytes):
//          +16..18 where they are: address low, high, bank (0 6502 memory, 1 or $90
//                  graphics RAM, 2,3 or $80,$81 display memory, $A0.. the flash store)
//          +19..21 how many
//          +22..24 where the loop starts ($FFFFFF or past the end: played once)
//          +25,26  samples a second that sound as the note 60 (middle C)
//          +27     0
//
//      A pitch is a note number with a fraction, 8.8: 60.0 is middle C, 69.0 is 440 Hz.
//
//      The first four voices are also the four channels of the old sound functions,
//      which queue plain square waves and noise by frequency (sndmanager.cpp).
//
//      A song is one block of memory with a stream of commands for each voice, played
//      here, from the sample interrupt, so it goes on while the 6502 is busy:
//
//          +0,1    'N','S'             +2      1 (version)     +3  instruments
//          +4,5    tempo, ticks a minute
//          +6,7    offset of the instrument table: an offset for each instrument
//          +8..23  offset of each voice's stream, 0 for a voice the song leaves alone
//      (offsets from the start of the song). The stream:
//          $00-$7F a note (60 middle C), sounding for the current length
//          $80-$BF the length becomes 1..64 ticks
//          $C0     a rest of the current length      $C1  the note goes on that long
//          $C2 n   the length becomes n ticks        $C3 i  instrument i
//          $C4 v   loudness 0..127                   $C5 p  pan, signed
//          $C6 n   repeat from here n times (0: for ever) ... $C7 to here
//          $C8 o   go to offset o                    $C9 o  call offset o ... $CA return
//          $CB t   tempo                             $CC s  transpose by s semitones
//          $CD q   a note sounds for q/8 of its length, then is released (8: all of it)
//          $CE m   marker m, which the 6502 can read (to keep time with the music)
//          $CF d   detune by d/256 semitone
//          $FF     the end of this voice's part
//      A voice that a program plays a sound on is left to it until that sound ends:
//      the song goes on silently on that voice meanwhile.
//
// ***************************************************************************************

#include "common.h"

#if defined(PICO) && !NEO_SOUND_IN_FLASH  									// (NEO_SOUND_IN_FLASH: the build's
#define RAMFUNC(x)  __time_critical_func(x)  									// choice; the sample interrupt is on
#define RAMDATA     __not_in_flash("snd")  										// core 0, which writes the flash with
#else  																			// interrupts off)
#define RAMFUNC(x)  x
#define RAMDATA
#endif

#define VOICES      SOUND_VOICES

enum { W_OFF = 0,W_PULSE,W_NOISE,W_TRIANGLE,W_SAW,W_SAMPLE };
enum { E_ATTACK = 0,E_DECAY,E_RELEASE,E_DONE };

#define ENV_MAX     (65535 << 8)                                                    // The envelope, 16.8
#define ENV_END     (64 << 8)                                                       // -60 dB: the note is over
#define PITCH_MAX   (127 << 16)

typedef struct _voice {
    uint8_t  wave;                                                                  // W_xxx. W_OFF: nothing is made
    uint8_t  envState;                                                              // E_xxx
    uint8_t  owner;                                                                 // A program's sound: the song keeps off
    uint8_t  legacy;                                                                // Played by frequency (the old functions)
    uint32_t phase,step;                                                            // The oscillator, 32 bits a cycle
    uint32_t duty;                                                                  // Pulse: high below this phase
    uint32_t inv,invShift;                                                          // 2^31 / (step >> invShift), for the edges
    int32_t  amp,ampTarget;                                                         // 0..32767: envelope x loudness
    int32_t  panL,panR;                                                             // 0..256, together 256
    uint32_t lfsr;int32_t held;                                                     // Noise
    const int8_t *data;                                                             // Samples: position 16.16 as pos and
    uint32_t pos,frac,end,loopLen;                                                  // frac, step 16.16
    // What the millisecond step works with
    int32_t  env;                                                                   // 0..ENV_MAX
    int32_t  attackStep,sustain;
    uint16_t decayK,releaseK;
    int32_t  level;                                                                 // 0..32767
    int32_t  pitch,lastPitch,sweep;                                                 // 16.16 semitones, sweep a millisecond
    uint32_t base;                                                                  // Samples: the step at note 60
    uint16_t vibPhase,vibStep,vibDelay,dutyPhase,dutyStep;
    uint8_t  vibDepth,dutyDepth,dutyBase;
    uint8_t  arp,arpTime,arpCount,arpIndex;
    uint8_t  volume,instVolume;
    int8_t   pan;
} VOICE;

static VOICE voices[VOICES];
static uint8_t voicesOn = 0;                                                        // A bit for each voice that is not
                                                                                    // W_OFF (set with the sample routine
                                                                                    // shut out): with none, and no song,
                                                                                    // a sample is only the retro sound

static uint32_t sampleRate = 0;                                                     // 0: not set up yet
static uint32_t ctlPeriod,ctlCount;                                                 // Samples in a millisecond
static uint32_t hzStep;                                                             // Phase step of 1 Hz
static uint32_t oscTop;                                                             // Phase step of note 120, >> 16
static int32_t  mixGain,mixLimit;                                                   // Master volume
static uint8_t  masterVolume = 128;

//
//      2^(n/12) as 16.16, the attack steps a millisecond and the decay factors a
//      millisecond (the envelope loses that many 65536ths of its height).
//
static const uint32_t RAMDATA ratioTable[13] = {
    65536,69433,73562,77936,82570,87480,92682,98193,104032,110218,116772,123715,131072
};
static const int32_t attackTable[16] = {
    8388480,2097120,1048560,699040,441499,299589,246720,209712,167770,67108,33554,20971,16777,5592,3355,2097
};
static const uint16_t decayTable[16] = {
    41427,14497,7701,5240,3360,2299,1899,1618,1298,522,262,164,131,44,26,16
};

//
//      The song
//
typedef struct _track {
    uint16_t pc;                                                                    // Offset of the next command, 0: over
    uint16_t wait,gate;                                                             // Ticks to the next one, to the release
    uint8_t  length,inst,volume,quant,depth;
    int8_t   pan,transpose,detune;
    struct { uint16_t pc;uint8_t count; } stack[3];
} TRACK;

static TRACK tracks[VOICES];
static struct {
    const uint8_t *base;
    uint32_t size;
    uint32_t acc;
    uint16_t tempo,ticks;
    volatile uint8_t state;                                                         // 0 stopped, 1 playing, 2 paused
    uint8_t marker;
} song;

// ***************************************************************************************
//
//                      Set up for the hardware's sample rate
//
// ***************************************************************************************

static void _SNDSetMaster(int volume) {
    masterVolume = volume;
    mixGain = volume * 341;                                                         // 128: a full voice is a third of the range
    mixLimit = (mixGain != 0) ? (int32_t)((32767u << 16) / mixGain) : 0;
}

static void _SNDSetup(void) {
    uint32_t rate = SNDGetSampleFrequency();
    ctlPeriod = rate / 1000;ctlCount = 0;
    hzStep = (uint32_t)((1ULL << 32) / rate);
    oscTop = (uint32_t)(((uint64_t)2143237 << 24) / rate) >> 16;                    // Note 120 is 8372.02 Hz
    for (int i = 0;i < VOICES;i++) voices[i].wave = W_OFF;
    voicesOn = 0;
    _SNDSetMaster(masterVolume);
    song.state = 0;
    sampleRate = rate;
}

// ***************************************************************************************
//
//                          Number of channels the old functions have
//
// ***************************************************************************************

int SNDGetChannelCount(void) {
    return SOUND_CHANNELS_MAX;
}

// ***************************************************************************************
//
//      Far addresses: the memory's start and how much there is from the address on
//
// ***************************************************************************************

static const uint8_t *_SNDFar(uint32_t bank,uint32_t offset,uint32_t *available) {
    const uint8_t *base;
    uint32_t size;
    if (bank == 0x00) { base = cpuMemory;size = 0x10000; }
    else if (bank == 0x01 || bank == 0x90) { base = gfxObjectMemory;size = 0x8000; }
    else if (bank == 0x02 || bank == 0x03) { base = graphicsMemory;size = 320*240;offset += (bank - 0x02) << 16; }
    else if (bank == 0x80 || bank == 0x81) { base = graphicsMemory;size = 320*240;offset += (bank - 0x80) << 16; }
    else if (bank >= FLASH_STORE_PAGE && FLSStore() != NULL) {
        base = FLSStore();size = FLASH_STORE_SIZE;offset += (bank - FLASH_STORE_PAGE) << 16;
    } else return NULL;
    if (offset >= size) return NULL;
    *available = size - offset;
    return base + offset;
}

static inline uint32_t _SNDGet24(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16); }

// ***************************************************************************************
//
//      A voice's step. Pulse and sawtooth edges are rounded off over two samples
//      (polyBLEP), for which the sample routine wants the step's reciprocal.
//
// ***************************************************************************************

static void RAMFUNC(_SNDSetStep)(VOICE *v,uint32_t step) {
    v->step = step;
    v->inv = 0;
    if ((v->wave == W_PULSE || v->wave == W_SAW) && step >= 0x10000 && step < 0x40000000) {
        uint32_t shift = 0;
        while ((step >> shift) >= 0x10000) shift++;
        v->invShift = shift;
        v->inv = 0x80000000u / (step >> shift);
    }
}

static void RAMFUNC(_SNDSetPitch)(VOICE *v,int32_t pitch) {
    if (pitch < 0) pitch = 0;
    if (pitch > PITCH_MAX) pitch = PITCH_MAX;
    uint32_t note = pitch >> 16,octave = (note * 43) >> 9,semitone = note - octave * 12;
    uint32_t ratio = ratioTable[semitone];
    ratio += ((ratioTable[semitone+1] - ratio) * ((pitch >> 8) & 0xFF)) >> 8;      // 65536..131072
    if (v->wave == W_SAMPLE) {
        uint32_t step = (v->base * (ratio >> 2)) >> 14;                             // In the octave of note 60
        step = (octave >= 5) ? step << (octave - 5) : step >> (5 - octave);
        if (step > (64 << 16)) step = 64 << 16;
        if (v->loopLen != 0 && (step >> 16) >= v->loopLen) step = (v->loopLen << 16) - 1;
        v->step = step;
    } else {
        uint32_t step = (oscTop * ratio) >> (10 - octave);
        if (v->wave == W_NOISE) step = (step >= 0x08000000) ? 0xFFFFFFFF : step << 5;
        _SNDSetStep(v,step);
    }
}

// ***************************************************************************************
//
//      A voice's millisecond: the envelope, then what moves the pitch and the pulse
//
// ***************************************************************************************

static void RAMFUNC(_SNDControl)(VOICE *v,uint32_t bit) {
    if (v->wave == W_OFF) { v->owner = 0;return; }
    int32_t e = v->env;
    switch (v->envState) {
        case E_ATTACK:
            e += v->attackStep;
            if (e >= ENV_MAX) { e = ENV_MAX;v->envState = E_DECAY; }
            break;
        case E_DECAY:
            e -= (int32_t)(((uint32_t)((e - v->sustain) >> 8) * v->decayK) >> 8);
            if (v->sustain == 0 && e < ENV_END) { e = 0;v->envState = E_DONE; }
            break;
        case E_RELEASE:
            e -= (int32_t)(((uint32_t)(e >> 8) * v->releaseK) >> 8) + 16;
            if (e < ENV_END) { e = 0;v->envState = E_DONE; }
            break;
        default:
            if (v->amp < 8) { v->wave = W_OFF;v->owner = 0;voicesOn &= ~bit;return; }
            break;
    }
    v->env = e;
    v->ampTarget = ((e >> 9) * v->level) >> 15;

    if (v->dutyDepth != 0) {
        v->dutyPhase += v->dutyStep;
        int32_t t = v->dutyPhase;
        if (t & 0x8000) t = 0xFFFF - t;
        int32_t d = v->dutyBase + (((t - 16384) * v->dutyDepth) >> 14);
        if (d < 8) d = 8;
        if (d > 248) d = 248;
        v->duty = (uint32_t)d << 24;
    }
    if (v->legacy) return;

    int32_t p = v->pitch;
    if (v->sweep != 0) {
        p += v->sweep;
        if (p < 0) p = 0;
        if (p > PITCH_MAX) p = PITCH_MAX;
        v->pitch = p;
    }
    if (v->arp != 0) {
        if (++v->arpCount >= v->arpTime) {
            v->arpCount = 0;
            if (++v->arpIndex == 3) v->arpIndex = 0;
        }
        if (v->arpIndex == 1) p += (v->arp >> 4) << 16;
        if (v->arpIndex == 2) p += (v->arp & 15) << 16;
    }
    if (v->vibDepth != 0) {
        if (v->vibDelay != 0) {
            v->vibDelay--;
        } else {
            v->vibPhase += v->vibStep;
            int32_t t = v->vibPhase;
            if (t & 0x8000) t = 0xFFFF - t;
            p += ((t - 16384) * v->vibDepth) >> 2;
        }
    }
    if (p != v->lastPitch) {
        v->lastPitch = p;
        _SNDSetPitch(v,p);
    }
}

// ***************************************************************************************
//
//                                      The song
//
// ***************************************************************************************

static void _SNDStart(VOICE *v,const uint8_t *inst,int32_t pitch,int volume,int pan);
static void _SNDRelease(VOICE *v);

static void _SNGEnd(int n,TRACK *t) {
    t->pc = 0;
    if (!voices[n].owner) _SNDRelease(voices+n);
}

static const uint8_t *_SNGInstrument(int i) {
    const uint8_t *s = song.base;
    if (i >= s[3]) return NULL;
    uint32_t table = s[6] | (s[7] << 8);
    if (table + i * 2 + 2 > song.size) return NULL;
    uint32_t offset = s[table + i*2] | (s[table + i*2 + 1] << 8);
    if (offset + 16 > song.size) return NULL;
    if ((s[offset] & 7) == 4 && offset + 28 > song.size) return NULL;
    return s + offset;
}

static void _SNGRun(int n,TRACK *t) {
    const uint8_t *s = song.base;
    VOICE *v = voices+n;
    for (int count = 0;count < 64;count++) {                                        // (a part that never waits is ended)
        if ((uint32_t)t->pc + 3 > song.size) break;
        const uint8_t *p = s + t->pc;
        uint8_t c = p[0];
        uint16_t word = p[1] | (p[2] << 8);
        if (c < 0x80 || c == 0xC0 || c == 0xC1) {                                   // What takes time
            t->pc++;
            t->wait = t->length;
            t->gate = (t->quant < 8) ? (t->length * t->quant) >> 3 : 0;
            if (t->quant < 8 && t->gate == 0) t->gate = 1;
            if (c == 0xC0) t->gate = 0;
            if (!v->owner) {
                if (c == 0xC0) {
                    _SNDRelease(v);
                } else if (c < 0x80) {
                    int32_t pitch = ((c + t->transpose) << 16) + (t->detune << 8);
                    const uint8_t *inst = _SNGInstrument(t->inst);
                    if (inst != NULL) { _SNDStart(v,inst,pitch,t->volume,t->pan);v->owner = 0; }
                }
            }
            return;
        }
        if (c < 0xC0) { t->length = (c & 0x3F) + 1;t->pc++;continue; }
        switch (c) {
            case 0xC2:  t->length = (p[1] != 0) ? p[1] : 1;t->pc += 2;break;
            case 0xC3:  t->inst = p[1];t->pc += 2;break;
            case 0xC4:  t->volume = p[1] & 0x7F;t->pc += 2;break;
            case 0xC5:  t->pan = (int8_t)p[1];t->pc += 2;break;
            case 0xC6:
            case 0xC9:
                if (t->depth == 3) { _SNGEnd(n,t);return; }
                t->stack[t->depth].pc = t->pc + ((c == 0xC6) ? 2 : 3);
                t->stack[t->depth].count = p[1];
                t->depth++;
                t->pc = (c == 0xC6) ? t->pc + 2 : word;
                break;
            case 0xC7:
                if (t->depth == 0) { _SNGEnd(n,t);return; }
                if (t->stack[t->depth-1].count == 0 || --t->stack[t->depth-1].count != 0) {
                    t->pc = t->stack[t->depth-1].pc;
                } else {
                    t->depth--;t->pc++;
                }
                break;
            case 0xC8:  t->pc = word;break;
            case 0xCA:
                if (t->depth == 0) { _SNGEnd(n,t);return; }
                t->pc = t->stack[--t->depth].pc;
                break;
            case 0xCB:  if (word != 0) song.tempo = word;
                        t->pc += 3;break;
            case 0xCC:  t->transpose = (int8_t)p[1];t->pc += 2;break;
            case 0xCD:  t->quant = p[1];t->pc += 2;break;
            case 0xCE:  song.marker = p[1];t->pc += 2;break;
            case 0xCF:  t->detune = (int8_t)p[1];t->pc += 2;break;
            default:    _SNGEnd(n,t);return;
        }
        if (t->pc == 0) break;
    }
    _SNGEnd(n,t);
}

static void __attribute__((noinline)) _SNGTick(void) {                              // (not in RAM: fifty times a second)
    bool going = false;
    song.ticks++;
    for (int n = 0;n < VOICES;n++) {
        TRACK *t = tracks+n;
        if (t->pc == 0) continue;
        going = true;
        if (t->gate != 0 && --t->gate == 0 && !voices[n].owner) _SNDRelease(voices+n);
        if (t->wait > 1) { t->wait--;continue; }
        _SNGRun(n,t);
    }
    if (!going) song.state = 0;
}

// ***************************************************************************************
//
//      The next sample: left in the low word, right in the high one, signed
//
// ***************************************************************************************

static inline int32_t _SNDEdge(const VOICE *v,uint32_t distance) {
    int32_t y = 32767 - (int32_t)(((distance >> v->invShift) * v->inv) >> 16);
    return (y * y) >> 15;
}

//
//      The retro sound added, and the sample made
//
static inline __attribute__((always_inline)) uint32_t _SNDRetro(int32_t left,int32_t right) {
    int32_t retro = RSDGetSample();                                                 // Retro sound, -127..127
    if (retro != 0) {
        retro *= 256;
        left += retro;right += retro;
        if (left > 32767) left = 32767;
        if (left < -32767) left = -32767;
        if (right > 32767) right = 32767;
        if (right < -32767) right = -32767;
    }
    return (left & 0xFFFF) | ((uint32_t)right << 16);
}

//
//      A sample when some voice sounds or a song plays (SNDGetNextSampleStereo has the rest).
//
static uint32_t __attribute__((noinline)) RAMFUNC(_SNDSample)(void) {
    uint32_t c = ctlCount;                                                          // The voices' milliseconds, in turn
    if ((c & 3) == 0) {
        if ((c >> 2) < VOICES) _SNDControl(voices + (c >> 2),1u << (c >> 2));
    } else if (c == 1 && song.state == 1) {
        song.acc += song.tempo;
        if (song.acc >= 60000) { song.acc -= 60000;_SNGTick(); }
    }
    if (++c >= ctlPeriod) c = 0;
    ctlCount = c;

    int32_t left = 0,right = 0;
    if (voicesOn != 0) {                                                            // (none: 0, and no mixing)
        for (VOICE *v = voices;v < voices+VOICES;v++) {
            int32_t s;
            uint32_t ph;
            switch (v->wave) {
                case W_PULSE:
                    ph = v->phase + v->step;v->phase = ph;
                    s = (ph < v->duty) ? 32767 : -32767;
                    if (v->inv != 0) {
                        uint32_t d = ph - v->duty;
                        if (ph < v->step) s -= _SNDEdge(v,ph);
                        else if ((uint32_t)(0 - ph) < v->step) s += _SNDEdge(v,0 - ph);
                        if (d < v->step) s += _SNDEdge(v,d);
                        else if ((uint32_t)(0 - d) < v->step) s -= _SNDEdge(v,0 - d);
                    }
                    break;
                case W_SAW:
                    ph = v->phase + v->step;v->phase = ph;
                    s = (int32_t)(ph >> 16) - 32768;
                    if (v->inv != 0) {
                        if (ph < v->step) s += _SNDEdge(v,ph);
                        else if ((uint32_t)(0 - ph) < v->step) s -= _SNDEdge(v,0 - ph);
                    }
                    break;
                case W_TRIANGLE:
                    ph = v->phase + v->step;v->phase = ph;
                    s = ph >> 15;
                    if (s & 0x10000) s = 0x1FFFF - s;
                    s -= 32768;
                    break;
                case W_NOISE:
                    ph = v->phase + v->step;v->phase = ph;
                    if (ph < v->step) {
                        uint32_t x = v->lfsr;
                        x ^= x << 13;x ^= x >> 17;x ^= x << 5;
                        v->lfsr = x;v->held = (int16_t)x;
                    }
                    s = v->held;
                    break;
                case W_SAMPLE: {
                    uint32_t pos = v->pos,next = pos + 1;
                    int32_t s0 = v->data[pos],s1;
                    if (next < v->end) s1 = v->data[next];
                    else s1 = (v->loopLen != 0) ? v->data[next - v->loopLen] : s0;
                    s = (s0 << 8) + (((s1 - s0) * (int32_t)v->frac) >> 8);
                    uint32_t f = v->frac + (v->step & 0xFFFF);
                    pos += (v->step >> 16) + (f >> 16);
                    v->frac = f & 0xFFFF;
                    if (pos >= v->end) {
                        if (v->loopLen == 0) { v->wave = W_OFF;pos = 0;voicesOn &= ~(1u << (v - voices)); }
                        else do { pos -= v->loopLen; } while (pos >= v->end);
                    }
                    v->pos = pos;
                    break;
                }
                default:
                    continue;
            }
            int32_t a = v->amp;
            a += (v->ampTarget - a) >> 4;                                               // No clicks when it changes
            v->amp = a;
            s = (s * a) >> 15;
            left += s * v->panL;right += s * v->panR;
        }

        left >>= 8;right >>= 8;                                                         // A full voice in the middle: 16383
        if (left > mixLimit) left = mixLimit;
        if (left < -mixLimit) left = -mixLimit;
        if (right > mixLimit) right = mixLimit;
        if (right < -mixLimit) right = -mixLimit;
        left = (left * mixGain) >> 16;right = (right * mixGain) >> 16;
    }

    return _SNDRetro(left,right);
}

uint32_t RAMFUNC(SNDGetNextSampleStereo)(void) {
    if (voicesOn != 0 || song.state == 1) return _SNDSample();                      // (both only once set up)
    if (sampleRate == 0) return 0;
    uint32_t c = ctlCount;                                                          // Nothing sounds, no song plays:
    if ((c & 3) == 0 && (c >> 2) < VOICES) voices[c >> 2].owner = 0;                // the voices' milliseconds do only
    if (++c >= ctlPeriod) c = 0;                                                    // what they do to a voice that is
    ctlCount = c;                                                                   // off (_SNDControl), and the
    return _SNDRetro(0,0);                                                          // voices are not mixed
}

//
//      The same as one value, -32767..32767, and as it used to be, -127..127
//
int16_t SNDGetNextSample16(void) {
    uint32_t s = SNDGetNextSampleStereo();
    return ((int16_t)(s & 0xFFFF) + (int16_t)(s >> 16)) / 2;
}

int16_t SNDGetNextSample(void) {
    return SNDGetNextSample16() / 256;
}

// ***************************************************************************************
//
//      Start a note on a voice. The voice is made in place with the sample interrupt shut
//      out, since that works on the voices too.
//
// ***************************************************************************************

static void _SNDSetLevel(VOICE *v) {
    v->level = (v->volume * 258 * v->instVolume) >> 8;
    int right = 128 + v->pan;
    v->panR = right;v->panL = 256 - right;
}

static void _SNDStart(VOICE *v,const uint8_t *inst,int32_t pitch,int volume,int pan) {
    static const uint8_t plain[16] = { 0,0x00,0xF1,128,0,0,0,0,0,0,0,0,0,0,255,0 };
    if (inst == NULL) inst = plain;
    uint8_t wave = (inst[0] & 7) + 1;
    if (wave > W_SAMPLE) wave = W_PULSE;
    const int8_t *data = NULL;
    uint32_t length = 0,loop = 0,rate = 0;
    if (wave == W_SAMPLE) {                                                         // A sample that is not there: the
        uint32_t available;                                                         // voice is left as it is
        length = _SNDGet24(inst+19);loop = _SNDGet24(inst+22);rate = inst[25] | (inst[26] << 8);
        data = (const int8_t *)_SNDFar(inst[18],inst[16] | (inst[17] << 8),&available);
        if (data == NULL) return;
        if (length > available) length = available;
        if (length < 2 || rate == 0) return;
        if (rate > 48000) rate = 48000;
    }
    uint32_t lock = SNDLock();                                                      // Made in place, the sample
    uint8_t oldWave = v->wave;                                                      // interrupt shut out (no copy
    decltype(v->amp) oldAmp = v->amp;                                               // on the stack: this also runs
    decltype(v->phase) oldPhase = v->phase;                                         // in that interrupt)
    VOICE *n = v;
    memset(n,0,sizeof(*n));
    n->wave = wave;
    voicesOn |= 1u << (v - voices);
    n->envState = E_ATTACK;
    n->attackStep = attackTable[inst[1] >> 4];
    n->decayK = decayTable[inst[1] & 15];
    n->sustain = (inst[2] >> 4) * (ENV_MAX / 15);
    n->releaseK = decayTable[inst[2] & 15];
    n->dutyBase = (inst[3] != 0) ? inst[3] : 128;
    n->duty = (uint32_t)n->dutyBase << 24;
    n->dutyDepth = inst[4] & 0x7F;
    n->dutyStep = (inst[5] * 4194) >> 10;
    n->dutyPhase = 0x4000;
    n->vibDepth = inst[6];
    n->vibStep = (inst[7] * 16777) >> 10;
    n->vibDelay = inst[8] * 10;
    n->vibPhase = 0x4000;
    n->arp = inst[9];
    n->arpTime = (inst[10] != 0) ? inst[10] : 20;
    n->sweep = ((int16_t)(inst[11] | (inst[12] << 8)) * 4194) >> 10;
    pan += (int8_t)inst[13];
    n->pan = (pan < -128) ? -128 : (pan > 127) ? 127 : pan;
    n->instVolume = (inst[14] != 0) ? inst[14] : 255;
    n->volume = (volume > 127) ? 127 : volume;
    _SNDSetLevel(n);
    n->lfsr = 0x2545F491;
    n->owner = 1;
    if (wave == W_SAMPLE) {
        n->data = data;
        n->end = length;
        n->loopLen = (loop < length) ? length - loop : 0;
        n->base = (rate << 16) / sampleRate;
        if ((inst[1] >> 4) == 0) {                                                  // Attack 0: at once, for drums
            n->env = ENV_MAX;n->envState = E_DECAY;
            n->amp = n->ampTarget = n->level;
        }
    }
    n->pitch = pitch;n->lastPitch = pitch;
    _SNDSetPitch(n,pitch);
    if (wave != W_SAMPLE && oldWave != W_OFF) {                                     // Take over what is sounding
        n->amp = oldAmp;
        if (oldWave != W_SAMPLE) n->phase = oldPhase;
    }
    SNDUnlock(lock);
}

static void _SNDRelease(VOICE *v) {
    if (v->wave != W_OFF && v->envState < E_RELEASE) v->envState = E_RELEASE;
}

// ***************************************************************************************
//
//                                  Mute all channels
//
// ***************************************************************************************

void SNDMuteAllChannels(void) {
    if (sampleRate == 0) _SNDSetup();
    uint32_t lock = SNDLock();
    song.state = 0;
    for (int i = 0;i < VOICES;i++) {
        tracks[i].pc = 0;
        voices[i].wave = W_OFF;
        voices[i].owner = 0;
    }
    voicesOn = 0;
    SNDUnlock(lock);
}

void SNDVoiceOff(uint8_t voice) {
    if (voice < VOICES) {
        uint32_t lock = SNDLock();
        voices[voice].wave = W_OFF;voices[voice].owner = 0;voicesOn &= ~(1u << voice);
        SNDUnlock(lock);
    }
}

// ***************************************************************************************
//
//      The old functions' note on a channel: a square wave or noise at a frequency
//
// ***************************************************************************************

void SNDUpdateSoundChannel(uint8_t channel,SOUND_CHANNEL *c) {
    if (sampleRate == 0) _SNDSetup();
    VOICE *v = voices+channel;
    if (c->isPlayingNote && c->currentFrequency > 0) {
        uint8_t wave = (c->currentType == SOUNDTYPE_NOISE) ? W_NOISE : W_PULSE;
        uint32_t frequency = c->currentFrequency;
        if (wave == W_NOISE) frequency *= 2;                                        // (two values each cycle, as it was)
        if (frequency > sampleRate / 2) frequency = sampleRate / 2;
        if (!(v->legacy && v->wave == wave && v->envState <= E_DECAY)) {
            static const uint8_t square[16] = { 0,0x00,0xF0,128,0,0,0,0,0,0,0,0,0,0,255,0 };
            static const uint8_t noise[16] = { 1,0x00,0xF0,128,0,0,0,0,0,0,0,0,0,0,255,0 };
            _SNDStart(v,(wave == W_NOISE) ? noise : square,60 << 16,c->currentVolume,0);
        }
        uint32_t lock = SNDLock();
        v->legacy = 1;
        v->volume = (c->currentVolume > 127) ? 127 : c->currentVolume;
        _SNDSetLevel(v);
        _SNDSetStep(v,(wave == W_NOISE && frequency >= sampleRate / 2) ? 0xFFFFFFFF : frequency * hzStep);
        SNDUnlock(lock);
    } else {
        if (v->legacy) _SNDRelease(v);
    }
}

// ***************************************************************************************
//
//      Play a note. p: voice (255: one that is free, or the quietest that is not the
//      song's), pitch low and high, loudness 0..127, pan, the instrument's address
//      low, high, bank (all 0: a plain square wave). Returns the voice in p[0].
//
// ***************************************************************************************

uint8_t SNDVoicePlay(uint8_t *p) {
    if (sampleRate == 0) _SNDSetup();
    int n = p[0];
    if (n == 255) {
        int32_t best = 0x7FFFFFFF;
        n = VOICES-1;
        for (int i = VOICES-1;i >= 0;i--) {
            if (song.state != 0 && tracks[i].pc != 0) continue;
            int32_t loud = (voices[i].wave == W_OFF) ? -1 : voices[i].amp;
            if (loud < best) { best = loud;n = i; }
        }
    }
    if (n >= VOICES) return 1;
    const uint8_t *inst = NULL;
    if (p[5] != 0 || p[6] != 0 || p[7] != 0) {
        uint32_t available;
        inst = _SNDFar(p[7],p[5] | (p[6] << 8),&available);
        if (inst == NULL || available < 16 || ((inst[0] & 7) == 4 && available < 28)) return 1;
    }
    _SNDStart(voices+n,inst,(p[1] << 8) | (p[2] << 16),p[3],(int8_t)p[4]);
    p[0] = n;
    return 0;
}

//
//      Let a voice's note go (255: every voice's)
//
uint8_t SNDVoiceRelease(uint8_t voice) {
    if (voice != 255 && voice >= VOICES) return 1;
    uint32_t lock = SNDLock();
    for (int i = 0;i < VOICES;i++) {
        if (voice == 255 || voice == i) _SNDRelease(voices+i);
    }
    SNDUnlock(lock);
    return 0;
}

//
//      Change a sounding voice: 0 its pitch (8.8), 1 loudness, 2 pan
//
uint8_t SNDVoiceSet(uint8_t voice,uint8_t what,uint16_t value) {
    if (voice >= VOICES || what > 2) return 1;
    VOICE *v = voices+voice;
    uint32_t lock = SNDLock();
    if (v->wave != W_OFF) {
        if (what == 0 && !v->legacy) v->pitch = value << 8;
        if (what == 1) v->volume = (value > 127) ? 127 : value;
        if (what == 2) v->pan = (int8_t)value;
        if (what != 0) _SNDSetLevel(v);
    }
    SNDUnlock(lock);
    return 0;
}

// ***************************************************************************************
//
//      The song. p[0]: 0 stop, 1 play the song at p[1..3] (address low, high, bank),
//      2 pause, 3 go on, anything else nothing. Returns in p[0] 0 stopped, 1 playing,
//      2 paused, in p[1],p[2] the ticks played and in p[3] the last marker.
//
// ***************************************************************************************

uint8_t SNDSong(uint8_t *p) {
    uint8_t error = 0;
    if (sampleRate == 0) _SNDSetup();
    if (p[0] == 0 || p[0] == 1) {
        if (song.state != 0) {
            song.state = 0;
            for (int i = 0;i < VOICES;i++) {
                if (tracks[i].pc != 0 && !voices[i].owner) _SNDRelease(voices+i);
                tracks[i].pc = 0;
            }
        }
    }
    if (p[0] == 1) {
        uint32_t available = 0;
        const uint8_t *s = _SNDFar(p[3],p[1] | (p[2] << 8),&available);
        if (s == NULL || available < 24 || s[0] != 'N' || s[1] != 'S' || s[2] != 1) {
            error = 1;
        } else {
            song.base = s;
            song.size = (available > 0x10000) ? 0x10000 : available;
            song.tempo = s[4] | (s[5] << 8);
            if (song.tempo == 0) song.tempo = 3000;
            song.acc = 0;song.ticks = 0;song.marker = 0;
            for (int i = 0;i < VOICES;i++) {
                TRACK *t = tracks+i;
                memset(t,0,sizeof(TRACK));
                t->pc = s[8+i*2] | (s[9+i*2] << 8);
                t->length = 12;t->volume = 100;t->quant = 8;
            }
            song.state = 1;
        }
    }
    if (p[0] == 2 && song.state == 1) {
        song.state = 2;
        for (int i = 0;i < VOICES;i++) {
            if (tracks[i].pc != 0 && !voices[i].owner) _SNDRelease(voices+i);
        }
    }
    if (p[0] == 3 && song.state == 2) song.state = 1;
    p[0] = song.state;
    p[1] = song.ticks & 0xFF;p[2] = song.ticks >> 8;
    p[3] = song.marker;
    return error;
}

// ***************************************************************************************
//
//      The whole sound. p[0]: master volume 0..254 (128 as it starts), 255 to leave
//      it. Returns it in p[0], the voices that sound as bits in p[1], and the time
//      the sample interrupt takes in p[2] (mean) and p[3] (longest since last asked).
//
// ***************************************************************************************

void SNDSettings(uint8_t *p) {
    if (sampleRate == 0) _SNDSetup();
    if (p[0] != 255) _SNDSetMaster(p[0]);
    p[0] = masterVolume;
    p[1] = 0;
    for (int i = 0;i < VOICES;i++) {
        if (voices[i].wave != W_OFF) p[1] |= 1 << i;
    }
    SNDSampleTime(p+2);
}

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//
// ***************************************************************************************
