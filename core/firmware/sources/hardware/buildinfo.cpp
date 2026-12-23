// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      buildinfo.cpp
//      Purpose :   What a program can learn about this build (API 1,14): the store's
//                  size, the build switches, and the thin margins: the heap left after
//                  start and how deep the two stacks have been.
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include "interface/buildinfo.h"

#ifndef NEO_CODE_TO_FLASH
#define NEO_CODE_TO_FLASH 0
#endif

extern "C" uint32_t __scratch_x_end__,__scratch_y_end__,__StackOneTop,__StackTop,__StackOneBottom,__StackBottom;
extern "C" size_t NEOHeapLeft(void);

#define STACK_PAINT (0x57AC57ACu)

//
//      Paint a stack's free words, from its bank's code up to "top" (core 1's before it is
//      started, core 0's below the caller's frame).
//
static void __attribute__((unused)) _BLDPaint(uint32_t *from,uint32_t *top) {
    while (from < top) *from++ = STACK_PAINT;
}

void __attribute__((noinline)) BLDPaintStack(int core) {
#if NEO_STACK_PAINT
    if (core == 1) {
        _BLDPaint(&__scratch_x_end__,&__StackOneTop);
    } else {
        uint32_t here;                                                          // Leave 64 bytes below this frame
        _BLDPaint(&__scratch_y_end__,(uint32_t *)(((uintptr_t)&here - 64) & ~3u));
    }
#endif
}

//
//      Bytes of a stack that have been used: from its top down to the lowest word that is
//      not the paint (more than the stack's size: it went into the gap below).
//
static uint16_t _BLDUsed(const uint32_t *bottom,const uint32_t *top) {
    const uint32_t *p = bottom;
    while (p < top && *p == STACK_PAINT) p++;
    return (uint16_t)((top - p) * 4);
}

static void _BLDSet16(uint8_t *p,uint32_t v) {
    p[0] = v & 0xFF;p[1] = (v >> 8) & 0xFF;
}

//
//      0: store size (0..3), switches (4,5), heap left (6,7)
//      1: core 0 stack used (0,1) and size (2,3), core 1 used (4,5) and size (6,7)
//      2: line buffers, UART and USB serial receive /256, drives, timers, LUNs,
//         CDC device and adapter FIFOs /16
//      3..5: the last restart, 6: start switches and history, 7: this start, 8..23: the last
//      8 starts (rescue.cpp)
//
bool BLDInformation(uint8_t which,uint8_t *p) {
    switch(which) {
        case 0: {
            uint32_t s = STORE_SIZE;
            p[0] = s & 0xFF;p[1] = (s >> 8) & 0xFF;p[2] = (s >> 16) & 0xFF;p[3] = s >> 24;
            uint16_t m = (NEO_OWN_STRTOD << 0) | (NEO_FS_TINY << 1) | (NEO_SOUND_IN_FLASH << 2) |
                         (NEO_CODE_TO_FLASH << 3) | (NEO_SIMPLE_HEAP << 4) | (NEO_HDMI_SOUND << 5) |
                         (NEO_PCL_OVERLAY << 6) | (NEO_DEFER_MOUNT << 7) | (NEO_SELFHEAL << 8) |
                         ((PCLIsActive() ? 1 : 0) << 12);
            _BLDSet16(p+4,m);
            size_t h = NEOHeapLeft();
            _BLDSet16(p+6,h > 0xFFFF ? 0xFFFF : h);
            return true;
        }
        case 1:
            _BLDSet16(p+0,_BLDUsed(&__scratch_y_end__,&__StackTop));
            _BLDSet16(p+2,(&__StackTop - &__StackBottom) * 4);
            _BLDSet16(p+4,_BLDUsed(&__scratch_x_end__,&__StackOneTop));
            _BLDSet16(p+6,(&__StackOneTop - &__StackOneBottom) * 4);
            return true;
        case 2:
            p[0] = DVI_N_TMDS_BUFFERS;p[1] = NEO_UART_RX / 256;p[2] = NEO_USBS_RX / 256;p[3] = NEO_FS_VOLUMES;
            p[4] = PICO_TIME_DEFAULT_ALARM_POOL_MAX_TIMERS;p[5] = NEO_MSC_MAXLUN;
            p[6] = NEO_CDC_BUFSIZE / 16;p[7] = NEO_CDCH_BUFSIZE / 16;
            return true;
    }
    return RESCUEInformation(which,p);                                          // 3..23: the last restart,
}                                                                               // the starts (rescue.cpp)

bool BLDStartSwitches(uint8_t *p) {                                             // API 1,15
    return RESCUEStartSwitches(p);
}
