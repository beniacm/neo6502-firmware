// ***************************************************************************************
//
//      rescue.cpp (NEO_RESCUE, off by default): for bring-up images. A firmware that dies while it starts goes back
//      to the USB boot loader by itself, so the next image can be loaded without hands.
//
//      - At start (a constructor that runs before all others, after the SDK's own start)
//        the watchdog is armed for 8 s; KBDSync feeds it, and 20 s after start it is
//        switched off, so a working firmware then runs as usual.
//      - A watchdog reset while armed (a hang, or a lock-up) and a hard fault on either
//        core (panics end there too) go to the boot loader.
//      - What happened is kept in watchdog scratch registers 2 and 3 (they live through
//        a reset, not through power off), and in 64 bytes at the top of RAM for picotool:
//          scratch 3   $5E5C0000 | cause << 8 | core   cause 1 hard fault, 3 watchdog
//          scratch 2   last mark (low byte) | pc << 8 (bit 31: RAM, bits 8..29 the offset)
//          $2003FF00   magic $5E5C0E50, cause, core, mark, pc, lr, sp, xpsr, check
//        The next image that gets to its boot line shows it there ("rescue: ...").
//      Nothing here uses the heap, the store, the PC link overlay, the display or the
//      alarm pool: only the watchdog, the timer counter and the boot ROM.
//
// ***************************************************************************************

#include "common.h"

#if NEO_RESCUE

#include <stdint.h>
#include <stdbool.h>
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include "hardware/structs/sio.h"
#include "hardware/timer.h"
#include "pico/bootrom.h"

#define R_ARMED   0xA4ED0000u
#define R_RECORD  0x5E5C0000u
#define R_MAGIC   0x5E5C0E50u
#define R_MIRROR  ((volatile uint32_t *)0x2003FF00u)

static uint32_t seen3,seen2;
static uint64_t until;
static volatile bool armed = false;

extern "C" {
void __real_watchdog_enable(uint32_t delay_ms,bool pause_on_debug);
void __real_watchdog_reboot(uint32_t pc,uint32_t sp,uint32_t delay_ms);
void __attribute__((noreturn)) __real_rom_reset_usb_boot(uint32_t mask,uint32_t disable);

static void _RESCUEOff(void) {
    hw_clear_bits(&watchdog_hw->ctrl,WATCHDOG_CTRL_ENABLE_BITS);
    if ((watchdog_hw->scratch[3] & 0xFFFF0000u) == R_ARMED) watchdog_hw->scratch[3] = 0;
    armed = false;
}

void __attribute__((noreturn)) RESCUEGo(uint32_t cause,uint32_t pc,uint32_t lr,uint32_t sp,uint32_t xpsr) {
    hw_clear_bits(&watchdog_hw->ctrl,WATCHDOG_CTRL_ENABLE_BITS);
    uint32_t core = sio_hw->cpuid;
    uint32_t mark = watchdog_hw->scratch[2] & 0xFF;
    uint32_t p = ((pc >> 28) == 2 ? 0x800000u : 0) | ((pc & 0x3FFFFF) >> 1 << 1);
    watchdog_hw->scratch[2] = mark | (p << 8);
    watchdog_hw->scratch[3] = R_RECORD | (cause << 8) | core;
    volatile uint32_t *m = R_MIRROR;
    m[1] = cause;m[2] = core;m[3] = mark;m[4] = pc;m[5] = lr;m[6] = sp;m[7] = xpsr;
    m[8] = R_MAGIC ^ cause ^ mark ^ pc;m[0] = R_MAGIC;
    __real_rom_reset_usb_boot(0,0);
}

void __attribute__((noreturn)) RESCUEFault(uint32_t pc,uint32_t lr,uint32_t sp,uint32_t xpsr) {
    RESCUEGo(1,pc,lr,sp,xpsr);
}

static void __attribute__((constructor(101))) _RESCUEStart(void) {
    uint32_t s3 = watchdog_hw->scratch[3];
    if ((s3 & 0xFFFF0000u) == R_ARMED && (watchdog_hw->reason & WATCHDOG_REASON_TIMER_BITS) != 0)
        RESCUEGo(3,0,0,0,0);                                                    // The last start hung
    if ((s3 & 0xFFFF0000u) == R_RECORD) { seen3 = s3;seen2 = watchdog_hw->scratch[2]; }
    watchdog_hw->scratch[2] = 1;
    watchdog_hw->scratch[3] = R_ARMED;
    until = time_us_64() + 20000000ull;
    armed = true;
    __real_watchdog_enable(8000,true);
}

void RESCUEMark(int n) {
    watchdog_hw->scratch[2] = (uint32_t)n;
}

void RESCUEPoll(void) {
    if (!armed) return;
    if (time_us_64() > until) { _RESCUEOff();return; }
    watchdog_update();
}

void RESCUEReport(void) {
    if (seen3 == 0) return;
    uint32_t p = seen2 >> 8;
    CONWriteString("rescue: cause %u core %u mark %u pc %08x\r",(unsigned)((seen3 >> 8) & 0xFF),
                   (unsigned)(seen3 & 0xFF),(unsigned)(seen2 & 0xFF),
                   (unsigned)(((p & 0x800000u) ? 0x20000000u : 0x10000000u) | (p & 0x3FFFFF)));
    watchdog_hw->scratch[3] = armed ? R_ARMED : 0;
    seen3 = 0;
}

void __wrap_watchdog_enable(uint32_t delay_ms,bool pause_on_debug) {           // The firmware's own
    _RESCUEOff();                                                               // resets and flash
    __real_watchdog_enable(delay_ms,pause_on_debug);                            // writes
}
void __wrap_watchdog_reboot(uint32_t pc,uint32_t sp,uint32_t delay_ms) {
    _RESCUEOff();
    __real_watchdog_reboot(pc,sp,delay_ms);
}
void __attribute__((noreturn)) __wrap_rom_reset_usb_boot(uint32_t mask,uint32_t disable) {
    _RESCUEOff();
    __real_rom_reset_usb_boot(mask,disable);
}
}

#endif
