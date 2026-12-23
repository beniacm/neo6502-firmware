// ***************************************************************************************
//
//      rescue.cpp: a start that dies or hangs does not leave the board frozen.
//
//      NEO_SELFHEAL (on): the board restarts as usual and the next start says why.
//      NEO_RESCUE (off, bring-up images): it goes to the USB boot loader instead, so the
//      next image can be loaded without hands.
//
//      - At start (a constructor that runs before all others, after the SDK's own start)
//        the watchdog is armed for 8.3 s, and a timer alarm (top interrupt priority, core
//        0) for 7 s. The main poll (KBDSync) feeds both, and so do the waits that have a
//        time limit of their own (a USB stick transfer, the PC disk).
//      - The alarm going off means core 0 has not got back to the main poll: its interrupt
//        takes the pc and lr where core 0 was (cause 3, hang). Interrupts off for good:
//        the watchdog itself restarts the board (cause 2, no pc). A hard fault on either
//        core (cause 1) and a panic (cause 4: pc is the panic's text, lr its caller) end
//        here too, also after the start.
//      - Off again once the 6502 program has started: the kernel has loaded BASIC (1,3),
//        and either autoexec.neo has been loaded (3,2) or another call came. At most 60 s.
//      - What happened is kept in watchdog scratch registers 0..3 (they live through a
//        reset, not through power off; the SDK uses 4..7) and in RAM that is not cleared:
//          scratch 0   $5EA1 << 16 | failed starts in a row << 8 | cause << 4 |
//                      core << 3 | after start << 2 | record << 1 | armed
//          scratch 1   lr          scratch 2   the last mark       scratch 3   pc
//        The next start shows it under its boot line, and API 1,14 parts 3..5 give it.
//      - Each failed start in a row is counted; from the third on, the start waits before
//        it goes on (5 s more each time, at most 60 s). A start that gets to the program
//        sets the count back to 0.
//      - Also kept (in RAM that is not cleared, checked with a sum; power off clears it): the
//        start switches (API 1,15), whether a stick and a USB device were mounted before, and
//        how the last 8 starts went (API 1,14 parts 6..23). After a restart that had a stick
//        or a device, a USB start that stays silent is recovered (usb_storage.cpp): the USB
//        host again, then up to 2 board restarts, then on without it.
//      - After the start the alarm watches each API call instead (30 s; a poll, as the main
//        poll or a wait with a limit, feeds it): one that hangs restarts the board (cause 3,
//        "running", the mark says which call).
//      - The firmware's own restarts hold the USB port in reset until the next start's host
//        (_RESCUEReboot), and the ladder can switch the hub's ports off and on.
//      - TinyUSB's host interrupt is wrapped: a data sequence error fails the transfer
//        instead of a panic; it and the connect interrupts are counted (API 1,14 part 24);
//        its switch of the shared endpoint at a SOF is kept from a set-up going out and from
//        a transfer younger than a frame (part 25). A fault or hang keeps r0..r7 (26..29).
//      Nothing here uses the heap, the store, the PC link overlay or the alarm pool; the
//      display only to report.
//
// ***************************************************************************************

#include "common.h"
#include "interface/rescue.h"

#if RESCUE_BUILT

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include "hardware/structs/sio.h"
#include "hardware/structs/timer.h"
#include "hardware/timer.h"
#include "hardware/irq.h"
#include "hardware/resets.h"
#include "hardware/structs/usb.h"
#include "hardware/structs/psm.h"
#include "pico/bootrom.h"
#include "pico/runtime.h"
#include "tusb.h"
#include "host/hub.h"

#define S_MAGIC     0x5EA10000u
#define S_MASK      0xFFFF0000u
#define S_ARMED     0x01u
#define S_RECORD    0x02u
#define S_AFTER     0x04u
#define S_CORE      0x08u

#define C_FAULT     1
#define C_WATCHDOG  2
#define C_HANG      3
#define C_PANIC     4

#define WD_MS       8300                                                        // (8.38 s at most)
#define HANG_US     7000000u
#define CAP_US      60000000u
#define API_US      30000000u                                                   // an API call may take

#define R_MAGIC     0x5E5C0E50u                                                 // NEO_RESCUE: for picotool
#define R_MIRROR    ((volatile uint32_t *)0x2003FF00u)

typedef struct {                                                                // Not cleared at start
    uint32_t vidpid;                                                            // the marked device's VID:PID
    uint32_t setup;                                                             // last control request:
    uint32_t setups;                                                            // address << 24 | request << 16
} HEALRAM;                                                                      // | value, and how many
static HEALRAM __uninitialized_ram(healRam);

static struct {                                                                 // What the last start left
    uint32_t s0,lr,mark,pc,vidpid,setup,setups;                                 // (r0..r7 at a fault or hang:
} seen;                                                                         // healRegs, kept as they are)

//
//      Kept through restarts (not power off, checked with a sum): the start switches, what
//      was mounted before, the ladder's restarts, and how the last 8 starts went.
//
typedef struct {
    uint8_t outcome,devices,lines,ladder;                                       // (OUT_..), USB devices
    uint16_t time,requests;                                                     // mounted, port lines,
    uint32_t mark,setup;                                                        // ladder; stick mounted after
} HIST;                                                                         // (10 ms), control requests

#define K_MAGIC     0x4B454550u
#define K_HIST      8
#define K_RESTARTS  2                                                           // The ladder's board restarts
#define K_PARKED    0x0001                                                      // flags: the port held in reset

typedef struct {                                                                // A fault injection (rescue.h)
    uint32_t magic;                                                             // INJ_MAGIC: armed
    uint8_t kind,arg,starts,count;                                              // starts left, tries left (3)
    uint8_t firedKind,firedArg,firedStart,spare;                                // the last that fired, the start
    uint8_t res[4];                                                             // (low byte) it fired in, what
    uint32_t mark;                                                              // came of it, the mark then
} INJ;

typedef struct {
    uint32_t magic,switches;
    uint8_t expect,restarts,next,count;                                         // expect: bit 0 a stick was
    uint16_t starts,flags;                                                      // mounted, bit 1 a device
    HIST hist[K_HIST];
    INJ inj;
    uint32_t check;
} KEEP;
static KEEP __uninitialized_ram(keep);

static HIST now;                                                                // This start
static uint8_t expectAtStart;
static uint32_t mountedMask;
static uint32_t hostStart;                                                      // (time_us_32, 0: not yet)
static bool usbDone = false;                                                    // (once: API 1,0 runs it again)

volatile uint8_t rescueStarting = 0;
volatile uint8_t rescueApi = 0;                                                 // After the start: API calls
static bool inApi = false;                                                      // watched (alarm, 30 s)
static bool parked = false;                                                     // This start: the port was held

static irq_handler_t hostIrq = NULL;                                            // TinyUSB's host interrupt, and
static bool hostIrqNext = false;                                                // what it saw (API 1,14 part 24)
static volatile uint16_t seqErrors = 0;
static volatile uint8_t connInts = 0,connSpeed = 0;
static volatile uint32_t seqWhere = 0;
static uint8_t recoveredOk = 0,recoveredFailed = 0;
static uint8_t holdSeen = 0;                                                    // bit 4 USB in reset at the
                                                                                // earliest, bit 5 still held
static volatile uint16_t sofHeld[3],sofPassed;                                  // SOFs kept from TinyUSB: a set-up
static uint32_t sofAddr = 0xFFFFFFFFu;                                          // going, other events, young
static int alarmNum = -1;
static uint32_t started,handover;
static uint8_t kernelStage = 0;                                                 // 1: BASIC loaded, 2: in 3,2
static uint8_t drivers[CFG_TUH_DEVICE_MAX+CFG_TUH_HUB+1];                        // Drivers opened, by address
static uint8_t injStage = 0;                                                    // INJ_FAULT, INJ_PANIC: its stage
static volatile uint8_t injSeqAddr = 0;                                         // INJ_SEQ: the stick, for the
                                                                                // host interrupt

extern "C" {
uint32_t __uninitialized_ram(healRegs)[8];                                      // r0..r7: lay_kernel.S (fault),
                                                                                // _RESCUEAlarm (hang)
void __real_watchdog_enable(uint32_t delay_ms,bool pause_on_debug);
void __real_watchdog_reboot(uint32_t pc,uint32_t sp,uint32_t delay_ms);
void __attribute__((noreturn)) __real_rom_reset_usb_boot(uint32_t mask,uint32_t disable);
uint16_t __real_hub_open(uint8_t rhport,uint8_t dev_addr,const tusb_desc_interface_t *d,uint16_t max_len);
uint16_t __real_hidh_open(uint8_t rhport,uint8_t dev_addr,const tusb_desc_interface_t *d,uint16_t max_len);
uint16_t __real_cdch_open(uint8_t rhport,uint8_t dev_addr,const tusb_desc_interface_t *d,uint16_t max_len);
uint16_t __real_msch_open(uint8_t rhport,uint8_t dev_addr,const tusb_desc_interface_t *d,uint16_t max_len);
bool __real_hub_set_config(uint8_t dev_addr,uint8_t itf);
bool __real_hidh_set_config(uint8_t dev_addr,uint8_t itf);
bool __real_cdch_set_config(uint8_t dev_addr,uint8_t itf);
bool __real_msch_set_config(uint8_t dev_addr,uint8_t itf);
bool __real_hcd_setup_send(uint8_t rhport,uint8_t dev_addr,const uint8_t setup[8]);
void __real_hcd_port_reset(uint8_t rhport);
void __real_irq_add_shared_handler(uint num,irq_handler_t handler,uint8_t order);
void __real_irq_remove_handler(uint num,irq_handler_t handler);

// ***************************************************************************************
//
//                              The watch: watchdog and alarm
//
// ***************************************************************************************

static void _RESCUEAlarm(void);

static uint32_t _KEEPSum(void) {
    const uint32_t *w = (const uint32_t *)&keep;
    uint32_t sum = 0x1234567u;
    for (unsigned i = 0;i < offsetof(KEEP,check) / 4;i++) sum = (sum << 3 | sum >> 29) ^ w[i];
    return sum;
}

static void _KEEPSave(void) {
    keep.check = _KEEPSum();
}

static void _KEEPPush(const HIST *h) {                                          // Newest first
    keep.hist[keep.next] = *h;
    keep.next = (keep.next + 1) % K_HIST;
    if (keep.count < K_HIST) keep.count++;
    _KEEPSave();
}

static bool _INJArmed(uint8_t kind) {                                          // Armed, and allowed to fire
    return keep.inj.magic == INJ_MAGIC && keep.inj.kind == kind && (keep.switches & SW_INJECT);
}

static void _INJFired(bool last) {                                              // It fires: noted (parts 30,
    keep.inj.firedKind = keep.inj.kind;keep.inj.firedArg = keep.inj.arg;      // 31); once (INJ_SILENT: its
    keep.inj.firedStart = (uint8_t)keep.starts;                                 // last try)
    for (int i = 0;i < 4;i++) keep.inj.res[i] = 0;
    keep.inj.mark = watchdog_hw->scratch[2];
    if (last) keep.inj.magic = 0;
    _KEEPSave();
}

static void _RESCUEFeed(void) {
    watchdog_update();
    if (alarmNum >= 0) timer_hw->alarm[alarmNum] = timer_hw->timerawl + HANG_US;
}

static void _RESCUEAlarmMask(void) {                                            // (any context)
    if (alarmNum >= 0) {
        hw_clear_bits(&timer_hw->inte,1u << alarmNum);
        timer_hw->armed = 1u << alarmNum;
    }
}

static void _RESCUEOff(void) {                                                  // The firmware's own resets,
    hw_clear_bits(&watchdog_hw->ctrl,WATCHDOG_CTRL_ENABLE_BITS);                // reboots and flash writes:
    _RESCUEAlarmMask();                                                         // not a failure
    uint32_t s0 = watchdog_hw->scratch[0];
    if ((s0 & S_MASK) == S_MAGIC) watchdog_hw->scratch[0] = s0 & ~S_ARMED;
    rescueStarting = 0;rescueApi = 0;inApi = false;
}

//
//      A restart of our own (a reset, the ladder, a failure): with the USB host running, the
//      port is held in reset (SE0) through the restart until the host starts again
//      (pclink.cpp), so the hub never sees its upstream port left floating. The watchdog
//      then restarts everything but the oscillators and the reset controller, and all
//      blocks but the USB controller, the PLLs, the flash pins and SYSCFG are put in reset
//      first, as at power on (the SDK's start does not reset those either). Start switch
//      SW_NOPARK: as the SDK's restart (everything but the oscillators).
//
static void __attribute__((noreturn)) _RESCUEReboot(void) {                    // (any context)
    hw_clear_bits(&watchdog_hw->ctrl,WATCHDOG_CTRL_ENABLE_BITS);
    _RESCUEAlarmMask();
    uint32_t keepResets = 0;
    if (hostStart != 0 && !PCLIsActive() && !(keep.switches & SW_NOPARK)) {
        irq_set_enabled(USBCTRL_IRQ,false);
        PCLPortHold();
        keep.flags |= K_PARKED;_KEEPSave();
        resets_hw->wdsel = 0;
        reset_block(RESETS_RESET_BITS & ~(RESETS_RESET_IO_QSPI_BITS | RESETS_RESET_PADS_QSPI_BITS |
                    RESETS_RESET_PLL_USB_BITS | RESETS_RESET_PLL_SYS_BITS | RESETS_RESET_USBCTRL_BITS |
                    RESETS_RESET_SYSCFG_BITS));
        keepResets = PSM_WDSEL_RESETS_BITS;
    }
    psm_hw->wdsel = PSM_WDSEL_BITS & ~(PSM_WDSEL_ROSC_BITS | PSM_WDSEL_XOSC_BITS | keepResets);
    watchdog_hw->scratch[4] = 0;                                                // (a normal start)
    hw_set_bits(&watchdog_hw->ctrl,WATCHDOG_CTRL_TRIGGER_BITS);
    while (true) {}
}

bool RESCUEParked(void) {                                                       // (this start: the flag is
    static bool asked = false;                                                  // taken the first time)
    if (!asked) {
        asked = true;
        parked = (keep.flags & K_PARKED) != 0;
        if (parked) { keep.flags &= ~K_PARKED;_KEEPSave(); }
    }
    return parked;
}

static void _RESCUEStarted(void) {                                              // The program runs
    _RESCUEOff();
    if (alarmNum >= 0 && !(keep.switches & SW_NOAPIWATCH)) {                    // The alarm stays for the
        hw_set_bits(&timer_hw->inte,1u << alarmNum);                            // API calls (disarmed)
        rescueApi = 1;
    } else if (alarmNum >= 0) {
        uint irq = TIMER_IRQ_0 + alarmNum;
        irq_set_enabled(irq,false);
        timer_hw->intr = 1u << alarmNum;
        irq_remove_handler(irq,_RESCUEAlarm);
        hardware_alarm_unclaim(alarmNum);
        alarmNum = -1;
    }
    watchdog_hw->scratch[0] = S_MAGIC;                                          // No failed starts now
    RESCUEMark(RS_RUNNING);
}

void __attribute__((noreturn)) RESCUEGo(uint32_t cause,uint32_t pc,uint32_t lr,uint32_t sp,uint32_t xpsr) {
    hw_clear_bits(&watchdog_hw->ctrl,WATCHDOG_CTRL_ENABLE_BITS);
    _RESCUEAlarmMask();
    uint32_t s0 = watchdog_hw->scratch[0];
    uint32_t count = ((s0 & S_MASK) == S_MAGIC) ? (s0 >> 8) & 0xFF : 0;
    bool starting = rescueStarting != 0;
    if (starting && count < 255) count++;
    uint32_t core = sio_hw->cpuid;
    watchdog_hw->scratch[1] = lr;
    watchdog_hw->scratch[3] = pc;
    watchdog_hw->scratch[0] = S_MAGIC | (count << 8) | (cause << 4) | (core ? S_CORE : 0) |
                              (starting ? 0 : S_AFTER) | S_RECORD;
#if NEO_RESCUE
    volatile uint32_t *m = R_MIRROR;
    uint32_t mark = watchdog_hw->scratch[2];
    m[1] = cause;m[2] = core;m[3] = mark;m[4] = pc;m[5] = lr;m[6] = sp;m[7] = xpsr;
    m[8] = R_MAGIC ^ cause ^ mark ^ pc;m[0] = R_MAGIC;
    __real_rom_reset_usb_boot(0,0);
#else
    _RESCUEReboot();                                                            // A normal start, now
#endif
}

void __attribute__((noreturn)) RESCUEFault(uint32_t pc,uint32_t lr,uint32_t sp,uint32_t xpsr) {
    RESCUEGo(C_FAULT,pc,lr,sp,xpsr);                                            // (lay_kernel.S)
}

void __attribute__((noreturn,used)) _RESCUEHang(uint32_t *frame) {              // Where core 0 was
    for (int i = 0;i < 4;i++) healRegs[i] = frame[i];                           // (r4..r7: _RESCUEAlarm)
    RESCUEGo(C_HANG,frame[6],frame[5],(uint32_t)(frame + 8),frame[7]);
}

static void __attribute__((naked)) _RESCUEAlarm(void) {                         // The exception frame:
    __asm volatile(                                                             // main or process stack
        "movs r0, #4\n"
        "mov  r1, lr\n"
        "tst  r0, r1\n"
        "beq  1f\n"
        "mrs  r0, psp\n"
        "b    2f\n"
        "1:\n"
        "mrs  r0, msp\n"
        "2:\n"
        "ldr  r1, 4f\n"
        "stm  r1!, {r4-r7}\n"
        "ldr  r1, 3f\n"
        "bx   r1\n"
        ".align 2\n"
        "3:\n"
        ".word _RESCUEHang\n"
        "4:\n"
        ".word healRegs+16\n");
}

void __attribute__((noreturn)) __wrap_panic(const char *fmt,...) {
    uint32_t here;
    RESCUEGo(C_PANIC,(uint32_t)fmt,(uint32_t)__builtin_return_address(0),(uint32_t)&here,0);
}

static void _RESCUEEarly(void) {                                                // The SDK's first step (before it
    if (resets_hw->reset & RESETS_RESET_USBCTRL_BITS) holdSeen |= 0x10;          // resets and clocks; its own USB
    else if (usb_hw->phy_direct_override != 0) holdSeen |= 0x20;                // step reads USB there too): USB
}                                                                               // in reset, or the port still held?
PICO_RUNTIME_INIT_FUNC(_RESCUEEarly,"00002");

static void __attribute__((constructor(101))) _RESCUEStart(void) {
    uint32_t s0 = watchdog_hw->scratch[0];
    if ((s0 & S_MASK) != S_MAGIC || keep.magic != K_MAGIC || keep.check != _KEEPSum()) {
        memset(&keep,0,sizeof(keep));                                           // Power on (or the RAM was
        keep.magic = K_MAGIC;                                                   // used, as by the boot loader)
    }
    keep.starts++;
    expectAtStart = keep.expect;
    if (keep.inj.magic == INJ_MAGIC) {                                          // An injection lasts 2 restarts
        if (keep.inj.starts == 0) keep.inj.magic = 0;                           // at most
        else {
            keep.inj.starts--;
            if ((keep.switches & SW_INJECT) && (keep.inj.kind == INJ_FAULT || keep.inj.kind == INJ_PANIC))
                injStage = keep.inj.arg;
        }
    }
    now.time = 0xFFFF;
    _KEEPSave();
    if ((s0 & S_MASK) != S_MAGIC) {
        s0 = S_MAGIC;                                                           // Power on: nothing before
    } else if ((s0 & (S_ARMED|S_RECORD)) == S_ARMED &&
               (watchdog_hw->reason & WATCHDOG_REASON_TIMER_BITS) != 0) {       // The watchdog went off
        uint32_t count = (s0 >> 8) & 0xFF;
        if (count < 255) count++;
        s0 = S_MAGIC | (count << 8) | (C_WATCHDOG << 4) | S_RECORD;
        watchdog_hw->scratch[1] = 0;watchdog_hw->scratch[3] = 0;
    }
    if (s0 & S_RECORD) {
        seen.s0 = s0;seen.lr = watchdog_hw->scratch[1];seen.mark = watchdog_hw->scratch[2];
        seen.pc = watchdog_hw->scratch[3];seen.vidpid = healRam.vidpid;seen.setup = healRam.setup;
        seen.setups = healRam.setups;
        uint32_t cause = (s0 >> 4) & 0xF;                                       // time: the panic text's first
        uint16_t what = (uint16_t)seen.pc;                                      // 2 characters, else pc; then
        if (cause == C_PANIC && seen.pc >= 0x10000000u && seen.pc < 0x101FFFFFu) // lr (low 16 bits each)
            what = ((const uint8_t *)seen.pc)[0] | (((const uint8_t *)seen.pc)[1] << 8);
        HIST h = { OUT_FAILED,(uint8_t)cause,0,keep.restarts,what,(uint16_t)seen.lr,seen.mark,seen.setup };
        _KEEPPush(&h);
    }
    healRam.vidpid = healRam.setup = healRam.setups = 0;
    if (RESCUEParked() && usb_hw->phy_direct_override == 0) {                  // Held through the restart? If
        usb_hw->muxing = USB_USB_MUXING_TO_PHY_BITS | USB_USB_MUXING_SOFTCON_BITS;  // not (something reset
        PCLPortHold();                                                          // USB), held from here on
    }
    watchdog_hw->scratch[2] = RS_START << 24;
    watchdog_hw->scratch[0] = (s0 & 0xFF00) | S_MAGIC | S_ARMED;                // The count goes on
    started = time_us_32();
    if (keep.switches & SW_NOWATCH) {                                           // (a start switch)
        watchdog_hw->scratch[0] = (s0 & 0xFF00) | S_MAGIC;
        return;
    }
    rescueStarting = 1;
    __real_watchdog_enable(WD_MS,true);
    alarmNum = hardware_alarm_claim_unused(false);
    if (alarmNum >= 0) {
        uint irq = TIMER_IRQ_0 + alarmNum;
        irq_set_exclusive_handler(irq,_RESCUEAlarm);
        irq_set_priority(irq,0);                                                // Above USB and all else
        _RESCUEFeed();
        hw_set_bits(&timer_hw->inte,1u << alarmNum);
        irq_set_enabled(irq,true);
    }
}

// ***************************************************************************************
//
//                                  Marks and the main poll
//
// ***************************************************************************************

static void _INJStage(int stage);

void RESCUEMark(int stage) {
    watchdog_hw->scratch[2] = (uint32_t)stage << 24;
    if (injStage != 0 && stage == injStage) _INJStage(stage);
}

void RESCUEMarkDev(int stage,uint8_t addr,uint16_t info) {
    watchdog_hw->scratch[2] = ((uint32_t)stage << 24) | ((uint32_t)addr << 16) | info;
    uint16_t vid,pid;
    if (addr != 0 && tuh_vid_pid_get(addr,&vid,&pid)) healRam.vidpid = ((uint32_t)vid << 16) | pid;
    if (injStage != 0 && stage == injStage) _INJStage(stage);
}

void RESCUEPoll(void) {
    if (inApi) timer_hw->alarm[alarmNum] = timer_hw->timerawl + API_US;         // (a poll: not stuck)
    if (!rescueStarting) return;
    uint32_t now = time_us_32();
    if (now - started > CAP_US ||                                               // BASIC loaded and nothing
        (kernelStage == 1 && now - handover > 2000000u)) {                      // more: it is running
        _RESCUEStarted();return;
    }
    _RESCUEFeed();
}

void _RESCUECommand(uint8_t group,uint8_t function,bool done,uint8_t error) {               // The kernel starts
    bool autoexec = (group == 3 && function == 2);                              // 1,2 (Esc?), 1,3 (BASIC),
    if (!done) {                                                                // maybe 3,2 (autoexec.neo),
        if (group == 1 && function == 3) RESCUEMark(RS_BASIC);                  // then the program
        else if (kernelStage == 1 && autoexec) { kernelStage = 2;RESCUEMark(RS_AUTOEXEC); }
        else if (kernelStage == 1) _RESCUEStarted();                            // BASIC's first call
    } else {
        if (group == 1 && function == 3) { kernelStage = 1;handover = time_us_32();RESCUEMark(RS_BASIC_DONE); }
        else if (kernelStage == 2 && autoexec) { RESCUEMarkDev(RS_AUTOEXEC_DONE,0,error);_RESCUEStarted(); }
    }
    if (!rescueApi) return;                                                     // After the start: an API call
    if (!done) {                                                                // that does not come back in
        watchdog_hw->scratch[2] = ((uint32_t)RS_API << 24) | (group << 8) | function;   // 30 s, and polls
        timer_hw->alarm[alarmNum] = timer_hw->timerawl + API_US;                // nothing meanwhile, is a hang
        inApi = true;                                                           // (cause 3, "running")
        if (keep.inj.magic == INJ_MAGIC && keep.inj.kind == INJ_API_HANG && (keep.switches & SW_INJECT) &&
            !(group == 1 && function == 15)) {                                  // (not the call that armed it)
            _INJFired(true);
            while (true) __asm volatile ("nop");                                // the watch must end it
        }
    } else {
        inApi = false;
        timer_hw->armed = 1u << alarmNum;
    }
}

// ***************************************************************************************
//
//                  The boot line's report, the wait after failed starts
//
// ***************************************************************************************

static const char *_RESCUEStage(uint32_t s) {
    static const char *const a[] = { "?","start","main","memory","video","core 1","core 1 up",
        "boot line","PC link try","PC link tried","PC link","USB host","storage wait left",
        "storage wait","mount","mount left","load BASIC","BASIC loaded","autoexec",
        "autoexec loaded","running","waiting","port reset","ladder: host","ladder: restart",
        "ladder: given up","API call","stick recovery","ladder: hub ports" };
    static const char *const u[] = { "device desc","config desc","drv open","drv open left",
        "set config","set config left","mounted","unmounted","HID mount","CDC mount",
        "MSC mount","inquiry" };
    if (s < sizeof(a)/sizeof(a[0])) return a[s];
    if (s >= RS_USB_DEVICE && s - RS_USB_DEVICE < sizeof(u)/sizeof(u[0])) return u[s - RS_USB_DEVICE];
    return "?";
}

void RESCUEReport(void) {
    static bool shown = false;
    if (shown) return;                                                          // (DSPReset again: once)
    shown = true;
    uint32_t count = (watchdog_hw->scratch[0] >> 8) & 0xFF;
    if (seen.s0 != 0) {
        static const char *const why[] = { "?","hard fault","watchdog","hang","panic" };
        uint32_t cause = (seen.s0 >> 4) & 0xF;
        CONWriteString("Restart: %s core %u%s, failed starts %u\r",why[cause < 5 ? cause : 0],
                       (unsigned)((seen.s0 & S_CORE) ? 1 : 0),(seen.s0 & S_AFTER) ? " (running)" : "",
                       (unsigned)count);
        uint32_t m = seen.mark;
        CONWriteString(" at %s dev %u %04x:%04x info %04x\r",_RESCUEStage(m >> 24),
                       (unsigned)((m >> 16) & 0xFF),(unsigned)(seen.vidpid >> 16),
                       (unsigned)(seen.vidpid & 0xFFFF),(unsigned)(m & 0xFFFF));
        if (cause == C_PANIC && seen.pc >= 0x10000000u && seen.pc < 0x10200000u) {
            char t[33];int i = 0;
            const char *p = (const char *)seen.pc;
            while (i < 32 && p[i] >= ' ' && p[i] < 127) { t[i] = p[i];i++; }
            t[i] = '\0';
            CONWriteString(" \"%s\" from %08x\r",t,(unsigned)seen.lr);
        } else {
            CONWriteString(" pc %08x lr %08x\r",(unsigned)seen.pc,(unsigned)seen.lr);
        }
        if (cause == C_FAULT || cause == C_HANG) {
            const uint32_t *r = healRegs;
            CONWriteString(" r0-3 %08x %08x %08x %08x\r",(unsigned)r[0],(unsigned)r[1],(unsigned)r[2],(unsigned)r[3]);
            CONWriteString(" r4-7 %08x %08x %08x %08x\r",(unsigned)r[4],(unsigned)r[5],(unsigned)r[6],(unsigned)r[7]);
        }
        CONWriteString(" last request dev %u %02x/%04x of %u\r",(unsigned)(seen.setup >> 24),
                       (unsigned)((seen.setup >> 16) & 0xFF),(unsigned)(seen.setup & 0xFFFF),
                       (unsigned)seen.setups);
        watchdog_hw->scratch[0] &= ~S_RECORD;
    }
    if (keep.switches != 0) CONWriteString("Start switches %04x (system function 15)\r",(unsigned)keep.switches);
    if (keep.inj.magic == INJ_MAGIC) CONWriteString("Fault injection %u armed%s\r",(unsigned)keep.inj.kind,
                                                    (keep.switches & SW_INJECT) ? "" : " (switch 29 off)");
    if (rescueStarting && count >= 3) {                                         // Slower after failed starts
        uint32_t wait = (count - 2) * 5;
        if (wait > 60) wait = 60;
        CONWriteString("%u failed starts in a row: waiting %u s\r",(unsigned)count,(unsigned)wait);
        RESCUEMark(RS_BACKOFF);
        uint64_t until = time_us_64() + wait * 1000000ull;
        while (time_us_64() < until) { _RESCUEFeed();sleep_us(10000); }
        started = time_us_32();
    }
}

//
//      API 1,14 parts 3..5 (buildinfo.cpp): 3: cause, flags (bit 0 core, 1 after the start,
//      7 built in), failed starts in a row before this start, now (0 off, 1 start watched),
//      last mark (4..7). 4: pc (0..3), lr (4..7). 5: VID:PID of the marked device (0..3),
//      last USB control request (4..7). All 0 if the last start did not fail.
//
static void _RESCUESet32(uint8_t *p,uint32_t v) {
    p[0] = v;p[1] = v >> 8;p[2] = v >> 16;p[3] = v >> 24;
}

bool RESCUEInformation(uint8_t which,uint8_t *p) {
    for (int i = 0;i < 8;i++) p[i] = 0;
    switch(which) {
        case 3:
            p[0] = (seen.s0 >> 4) & 0xF;
            p[1] = 0x80 | ((seen.s0 & S_CORE) ? 1 : 0) | ((seen.s0 & S_AFTER) ? 2 : 0);
            p[2] = (seen.s0 >> 8) & 0xFF;
            p[3] = rescueStarting | (rescueApi << 1);
            _RESCUESet32(p+4,seen.s0 ? seen.mark : 0);
            return true;
        case 4:
            _RESCUESet32(p,seen.pc);_RESCUESet32(p+4,seen.lr);
            return true;
        case 5:
            _RESCUESet32(p,seen.vidpid);_RESCUESet32(p+4,seen.setup);
            return true;
        case 6:
            _RESCUESet32(p,keep.switches);p[4] = keep.count;p[5] = keep.restarts;
            p[6] = keep.starts & 0xFF;p[7] = keep.starts >> 8;
            return true;
        case 24:                                                                // The USB host's interrupt
            p[0] = seqErrors & 0xFF;p[1] = seqErrors >> 8;                      // (rescue.cpp, below)
            p[2] = recoveredOk;p[3] = recoveredFailed;p[4] = connInts;
            p[5] = connSpeed | ((usb_hw->sie_status & USB_SIE_STATUS_LINE_STATE_BITS) & 0xC) | holdSeen |
                   (parked ? 0x40 : 0) | (hostIrq != NULL ? 0x80 : 0);
            p[6] = seqWhere & 0x7F;p[7] = (seqWhere >> 16) & 0xF;
            return true;
        case 25:                                                                // SOFs kept from TinyUSB's
            for (int i = 0;i < 3;i++) { p[2*i] = sofHeld[i] & 0xFF;p[2*i+1] = sofHeld[i] >> 8; }   // switch,
            p[6] = sofPassed & 0xFF;p[7] = sofPassed >> 8;                      // and let through
            return true;
        case 26: case 27: case 28: case 29:                                     // r0..r7 at the last restart's
            if (((seen.s0 >> 4) & 0xF) == C_FAULT || ((seen.s0 >> 4) & 0xF) == C_HANG) {   // fault or hang
                _RESCUESet32(p,healRegs[(which - 26) * 2]);_RESCUESet32(p+4,healRegs[(which - 26) * 2 + 1]);
            }
            return true;
        case 30: {                                                              // The fault injection: armed
            bool armed = keep.inj.magic == INJ_MAGIC;                           // (kind, argument, starts and
            p[0] = armed ? keep.inj.kind : 0;p[1] = keep.inj.arg;               // tries left), the last that
            p[2] = keep.inj.starts;p[3] = keep.inj.count;                       // fired (kind, argument, in
            p[4] = keep.inj.firedKind;p[5] = keep.inj.firedArg;                 // which start), this start
            p[6] = keep.inj.firedStart;p[7] = (uint8_t)keep.starts;
            return true;
        }
        case 31:                                                                // What came of it, the mark
            for (int i = 0;i < 4;i++) p[i] = keep.inj.res[i];                   // when it fired
            _RESCUESet32(p+4,keep.inj.mark);
            return true;
        case 7: {
            HIST h = now;
            h.devices = RESCUEDevices();
            h.requests = healRam.setups > 0xFFFF ? 0xFFFF : healRam.setups;
            memcpy(p,&h,8);
            return true;
        }
    }
    if (which >= 8 && which < 8 + 2 * K_HIST) {                                 // The history, newest first
        unsigned n = (which - 8) / 2;
        if (n < keep.count) {
            const HIST *h = &keep.hist[(keep.next + K_HIST - 1 - n) % K_HIST];
            memcpy(p,(const uint8_t *)h + ((which & 1) ? 8 : 0),8);
        }
        return true;
    }
    return false;
}

//
//      API 1,15: Parameter:0 0 read, 1 set the switches from Parameters:4..7, 2 clear the
//      history, 3 arm a fault injection (Parameter:1 its kind, 0 none; 2 its argument;
//      4..7 INJ_MAGIC). Gives the switches in Parameters:0..3, 1 in Parameter:4, the armed
//      injection in 5.
//
bool RESCUEStartSwitches(uint8_t *p) {
    bool ok = true;
    if (p[0] == 1) {
        keep.switches = p[4] | (p[5] << 8) | (p[6] << 16) | ((uint32_t)p[7] << 24);
    } else if (p[0] == 2) {
        keep.count = keep.next = 0;keep.restarts = 0;
    } else if (p[0] == 3) {                                                     // A fault injection: kind,
        uint32_t m = p[4] | (p[5] << 8) | (p[6] << 16) | ((uint32_t)p[7] << 24);   // argument, the magic value
        if (p[1] == 0) keep.inj.magic = 0;                                      // (0: none)
        else if (m != INJ_MAGIC || p[1] > INJ_LAST) ok = false;
        else {
            keep.inj.magic = INJ_MAGIC;keep.inj.kind = p[1];keep.inj.arg = p[2];
            keep.inj.starts = 2;
            if (p[1] == INJ_SILENT) {
                if (keep.inj.arg < 1) keep.inj.arg = 1;
                if (keep.inj.arg > 3) keep.inj.arg = 3;
            }
            keep.inj.count = (p[1] == INJ_SILENT) ? keep.inj.arg : 0;
        }
    }
    _KEEPSave();
    for (int i = 0;i < 8;i++) p[i] = 0;
    _RESCUESet32(p,keep.switches);p[4] = 1;
    p[5] = keep.inj.magic == INJ_MAGIC ? keep.inj.kind : 0;
    return ok;
}

// ***************************************************************************************
//
//      Fault injection (rescue.h): the recovery paths made to run. Each fires once, when
//      it is armed (API 1,15 Parameter:0 3, the magic value) and start switch SW_INJECT is
//      set; parts 30, 31 say what fired and what came of it, the history and parts 3..5,
//      26..29 how a failure was caught.
//
// ***************************************************************************************

extern "C" const uint32_t __attribute__((used)) _rescueInjRegs[8] = {           // r0..r7 at the injected fault
    0x494E4A30u,0x494E4A31u,0x494E4A32u,0x494E4A33u,0x494E4A34u,0x494E4A35u,0x494E4A36u,0x494E4A37u
};

static void __attribute__((naked,noreturn,noinline)) _INJFault(void) {
    __asm volatile(
        "ldr r0, 1f\n"
        "ldm r0, {r0-r7}\n"
        "udf #0\n"
        ".align 2\n"
        "1:\n"
        ".word _rescueInjRegs\n");
}

static void _INJStage(int stage) {                                              // A mark of the start
    if (!rescueStarting || !(_INJArmed(INJ_FAULT) || _INJArmed(INJ_PANIC)) || stage != keep.inj.arg) return;
    injStage = 0;
    bool fault = keep.inj.kind == INJ_FAULT;
    _INJFired(true);
    if (fault) _INJFault();
    panic("Injected panic at stage %d",stage);
}

uint8_t RESCUEInjectStick(uint8_t addr) {                                       // A stick transfer starts
    static const uint8_t kinds[3] = { INJ_STICK_FAIL,INJ_STICK_SILENT,INJ_SEQ };
    for (int i = 0;i < 3;i++) {
        if (_INJArmed(kinds[i])) {
            _INJFired(true);
            if (kinds[i] == INJ_SEQ) injSeqAddr = addr;
            return kinds[i];
        }
    }
    return 0;
}

void RESCUEInjectDone(uint8_t tries,uint8_t result,bool dead) {                // ... and has ended: tries, its
    uint8_t k = keep.inj.firedKind;                                             // result (FatFs), recoveries
    keep.inj.res[0] = tries;keep.inj.res[1] = result;keep.inj.res[2] = recoveredOk;   // that worked, then:
    keep.inj.res[3] = (k == INJ_STICK_SILENT) ? (dead ? 1 : 0) :                // left out; sequence errors;
                      (k == INJ_SEQ) ? (uint8_t)seqErrors : recoveredFailed;    // recoveries that failed
    _KEEPSave();
}

bool RESCUEInjectSilent(void) {                                                 // The storage wait: the stick
    if (!_INJArmed(INJ_SILENT) || keep.inj.count == 0) return false;            // seems silent (it is there)
    uint8_t left = keep.inj.count - 1;
    if (keep.inj.count == keep.inj.arg) _INJFired(left == 0);                   // (the first try)
    else if (left == 0) keep.inj.magic = 0;
    keep.inj.count = left;
    _KEEPSave();
    return true;
}

// ***************************************************************************************
//
//      The USB start: what was there before a restart, and the ladder when it stays silent
//
// ***************************************************************************************

uint32_t RESCUESwitches(void) {
    return keep.switches;
}

void RESCUELines(uint8_t lines) {
    now.lines = lines;
}

void RESCUEHostStarted(void) {
    if (hostStart == 0) hostStart = time_us_32() | 1;
}

uint8_t RESCUEDevices(void) {
    uint8_t n = 0;
    for (uint32_t m = mountedMask;m != 0;m &= m - 1) n++;
    return n;
}

uint8_t RESCUEUSBExpected(void) {                                               // Only after a restart
    return usbDone ? 0 : expectAtStart;                                         // that had them
}

void RESCUEStickMounted(void) {
    if (now.time == 0xFFFF && hostStart != 0) {
        uint32_t t = (time_us_32() - hostStart) / 10000;
        now.time = t > 0xFFFE ? 0xFFFE : (uint16_t)t;
    }
    if ((keep.expect & 3) != 3) { keep.expect |= 3;_KEEPSave(); }
}

static void _RESCUEEntry(uint8_t outcome) {
    now.outcome = outcome;
    now.devices = RESCUEDevices();
    now.ladder = (now.ladder & 0xF0) | (keep.restarts & 0x0F);
    now.requests = healRam.setups > 0xFFFF ? 0xFFFF : healRam.setups;
    now.mark = watchdog_hw->scratch[2];
    now.setup = healRam.setup;
    _KEEPPush(&now);
}

//
//      One line per ladder step, what the port did: the lines before, during and after its
//      reset (0 SE0, J, K, 1 SE1; P: held through the restart; -: no reset), control
//      requests sent, devices mounted, the last mark, the last request (address:request/
//      value), the speed the controller saw at its last connect interrupt, how many came.
//
static void _RESCUEEvidence(void) {
    static const char ls[] = "0JK1";
    uint8_t l = now.lines;
    uint32_t m = watchdog_hw->scratch[2],q = healRam.setup;
    CONWriteString(" %c%c%c%c rq %u dev %u m %08x ls %u:%02x/%04x s%u c%u\r",
                   (l & 0x40) ? 'P' : ' ',ls[l & 3],(l & 0x80) ? ls[(l >> 2) & 3] : '-',
                   (l & 0x80) ? ls[(l >> 4) & 3] : '-',(unsigned)healRam.setups,(unsigned)RESCUEDevices(),
                   (unsigned)m,(unsigned)(q >> 24),(unsigned)((q >> 16) & 0xFF),(unsigned)(q & 0xFFFF),
                   (unsigned)connSpeed,(unsigned)connInts);
}

static volatile int8_t ctrlDone;
static void _RESCUECtrlDone(tuh_xfer_t *x) { ctrlDone = (x->result == XFER_RESULT_SUCCESS) ? 1 : 0; }

static bool _RESCUEHubPort(uint8_t hub,uint8_t port,bool on) {                 // A port's power, 1 s at most
    ctrlDone = -1;
    bool sent = on ? hub_port_set_feature(hub,port,HUB_FEATURE_PORT_POWER,_RESCUECtrlDone,0)
                   : hub_port_clear_feature(hub,port,HUB_FEATURE_PORT_POWER,_RESCUECtrlDone,0);
    if (!sent) return false;
    uint64_t until = time_us_64() + 1000000;
    while (ctrlDone < 0 && time_us_64() < until) { tuh_task();RESCUEPoll(); }
    return ctrlDone == 1;
}

static uint8_t _RESCUEHubPower(void) {                                          // The first hub's ports off
    uint8_t hub = 0;                                                            // for a second, then on: what
    for (uint8_t a = 1;a < sizeof(drivers) && hub == 0;a++)                     // is behind them starts afresh
        if ((drivers[a] & (1 << 1)) && (mountedMask & (1u << a))) hub = a;      // (if the hub switches them)
    if (hub == 0) return 0;
    uint8_t ports = 0,before = RESCUEDevices();
    while (ports < 8 && _RESCUEHubPort(hub,ports + 1,false)) ports++;           // (up to the first refused)
    uint64_t until = time_us_64() + 1000000;
    while (time_us_64() < until) { tuh_task();RESCUEPoll(); }
    uint8_t during = RESCUEDevices();                                           // (the same: the hub does not
    for (uint8_t p = 1;p <= ports;p++) _RESCUEHubPort(hub,p,true);              // switch its ports' power)
    CONWriteString("USB: %u hub ports off, devices %u then %u\r",(unsigned)ports,(unsigned)before,(unsigned)during);
    if (keep.inj.firedKind == INJ_SILENT && keep.inj.firedStart == (uint8_t)keep.starts) {
        keep.inj.res[1] = ports;keep.inj.res[2] = before;keep.inj.res[3] = during;_KEEPSave();
    }
    return ports;
}

bool RESCUELadder(void) {                                                       // Expected, but nothing came
    if (usbDone) return false;
    bool stick = (expectAtStart & 1) != 0;
    const char *what = stick ? "no stick" : "nothing answered";
    _RESCUEEvidence();
    if (keep.switches & SW_NOLADDER) {
        CONWriteString("USB: %s (no recovery)\r",what);
        return false;
    }
    if (!(now.ladder & 0x10)) {                                                 // 1: the USB host again
        now.ladder |= 0x10;
        CONWriteString("USB: %s, USB host again\r",what);
        RESCUEMark(RS_LADDER_HOST);
        PCLHostRestart();
        return true;
    }
    if (!(now.ladder & 0x20) && !(keep.switches & SW_NOPOWER) && RESCUEDevices() > 0) {
        now.ladder |= 0x20;                                                     // 2: the hub's ports off, on
        RESCUEMark(RS_LADDER_POWER);
        CONWriteString("USB: %s, hub ports off and on\r",what);
        uint8_t n = _RESCUEHubPower();
        if (n > 0) return true;
        CONWriteString("USB: no hub port switched\r");
    }
    if (keep.restarts < K_RESTARTS) {                                           // 3: the board again
        keep.restarts++;
        RESCUEMark(RS_LADDER_BOOT);
        _RESCUEEntry(OUT_RESTARTING);
        CONWriteString("USB: %s, restart %u of %u\r",what,(unsigned)keep.restarts,(unsigned)K_RESTARTS);
        sleep_ms(500);
        _RESCUEOff();                                                           // (not a failed start)
        _RESCUEReboot();
    }
    RESCUEMark(RS_LADDER_GIVE);                                                 // 4: on without it
    CONWriteString("USB: %s after %u restarts, going on%s\r",what,(unsigned)K_RESTARTS,
                   stick ? ": plug the stick in again" : "");
    keep.expect = 0;                                                            // (not again next time)
    _KEEPSave();
    return false;
}

void RESCUERecovered(bool ok) {
    if (ok) { if (recoveredOk < 255) recoveredOk++; }
    else if (recoveredFailed < 255) recoveredFailed++;
}

void RESCUEUSBDone(bool stick,bool pclink) {                                    // The storage wait is over
    if (usbDone) return;
    usbDone = true;
    uint8_t outcome = OUT_PLAIN;
    if (pclink) outcome = OUT_PCLINK;
    else if (stick) outcome = keep.restarts ? OUT_STICK_BOOT : (now.ladder & 0x10) ? OUT_STICK_HOST : OUT_STICK;
    else if ((expectAtStart & 1) || ((expectAtStart & 2) && RESCUEDevices() == 0)) outcome = OUT_GIVEN_UP;
    _RESCUEEntry(outcome);
    if (keep.inj.firedKind == INJ_SILENT && keep.inj.res[0] == 0) keep.inj.res[0] = outcome;
    keep.restarts = 0;
    _KEEPSave();
}

// ***************************************************************************************
//
//      The firmware's own watchdog uses, reboots and the boot loader: no failure
//
// ***************************************************************************************

void __wrap_watchdog_enable(uint32_t delay_ms,bool pause_on_debug) {           // (all of the firmware's are
    _RESCUEOff();                                                               // a restart now: 1 ms, then
    if (delay_ms <= 1) _RESCUEReboot();                                         // a loop)
    __real_watchdog_enable(delay_ms,pause_on_debug);
}
void __wrap_watchdog_reboot(uint32_t pc,uint32_t sp,uint32_t delay_ms) {
    _RESCUEOff();
    if (pc == 0 && delay_ms <= 1) _RESCUEReboot();
    __real_watchdog_reboot(pc,sp,delay_ms);
}
void __attribute__((noreturn)) __wrap_rom_reset_usb_boot(uint32_t mask,uint32_t disable) {
    _RESCUEOff();
    __real_rom_reset_usb_boot(mask,disable);
}

// ***************************************************************************************
//
//          USB host marks: TinyUSB's callbacks, and its class drivers wrapped
//
// ***************************************************************************************

void tuh_enum_descriptor_device_cb(uint8_t daddr,const tusb_desc_device_t *d) {
    if (daddr < sizeof(drivers)) drivers[daddr] = 0;
    watchdog_hw->scratch[2] = ((uint32_t)RS_USB_DEVICE << 24) | ((uint32_t)daddr << 16) | d->bDeviceClass;
    healRam.vidpid = ((uint32_t)d->idVendor << 16) | d->idProduct;
}

bool tuh_enum_descriptor_configuration_cb(uint8_t daddr,uint8_t cfg_index,const tusb_desc_configuration_t *d) {
    (void)d;
    RESCUEMarkDev(RS_USB_CONFIG,daddr,cfg_index);
    return true;
}

void tuh_mount_cb(uint8_t daddr) {
    RESCUEMarkDev(RS_USB_MOUNT,daddr,daddr < sizeof(drivers) ? drivers[daddr] : 0);
    if (daddr < 32) mountedMask |= 1u << daddr;
    if (!(keep.expect & 2)) { keep.expect |= 2;_KEEPSave(); }
}

void tuh_umount_cb(uint8_t daddr) {
    RESCUEMarkDev(RS_USB_UNMOUNT,daddr,0);
    if (daddr < 32) mountedMask &= ~(1u << daddr);
}

static uint16_t _RESCUEOpen(uint8_t drv,uint16_t (*f)(uint8_t,uint8_t,const tusb_desc_interface_t *,uint16_t),
                            uint8_t rhport,uint8_t a,const tusb_desc_interface_t *d,uint16_t n) {
    uint16_t info = (drv << 12) | ((d->bInterfaceNumber & 0xF) << 8) | d->bInterfaceClass;
    RESCUEMarkDev(RS_USB_OPEN,a,info);
    uint16_t r = f(rhport,a,d,n);
    if (r != 0 && a < sizeof(drivers)) drivers[a] |= 1 << drv;
    RESCUEMarkDev(RS_USB_OPENED,a,info);
    return r;
}

static bool _RESCUESetConfig(uint8_t drv,bool (*f)(uint8_t,uint8_t),uint8_t a,uint8_t itf) {
    uint16_t info = (drv << 12) | ((itf & 0xF) << 8);
    RESCUEMarkDev(RS_USB_SETCFG,a,info);
    bool r = f(a,itf);
    RESCUEMarkDev(RS_USB_SETCFGD,a,info | (r ? 1 : 0));
    return r;
}

uint16_t __wrap_hub_open(uint8_t r,uint8_t a,const tusb_desc_interface_t *d,uint16_t n) { return _RESCUEOpen(1,__real_hub_open,r,a,d,n); }
uint16_t __wrap_hidh_open(uint8_t r,uint8_t a,const tusb_desc_interface_t *d,uint16_t n) { return _RESCUEOpen(2,__real_hidh_open,r,a,d,n); }
uint16_t __wrap_cdch_open(uint8_t r,uint8_t a,const tusb_desc_interface_t *d,uint16_t n) { return _RESCUEOpen(3,__real_cdch_open,r,a,d,n); }
uint16_t __wrap_msch_open(uint8_t r,uint8_t a,const tusb_desc_interface_t *d,uint16_t n) { return _RESCUEOpen(4,__real_msch_open,r,a,d,n); }
bool __wrap_hub_set_config(uint8_t a,uint8_t itf) { return _RESCUESetConfig(1,__real_hub_set_config,a,itf); }
bool __wrap_hidh_set_config(uint8_t a,uint8_t itf) { return _RESCUESetConfig(2,__real_hidh_set_config,a,itf); }
bool __wrap_cdch_set_config(uint8_t a,uint8_t itf) { return _RESCUESetConfig(3,__real_cdch_set_config,a,itf); }
bool __wrap_msch_set_config(uint8_t a,uint8_t itf) { return _RESCUESetConfig(4,__real_msch_set_config,a,itf); }

bool __wrap_hcd_setup_send(uint8_t rhport,uint8_t dev_addr,const uint8_t setup[8]) {
    healRam.setup = ((uint32_t)dev_addr << 24) | ((uint32_t)setup[1] << 16) | setup[2] | (setup[3] << 8);
    healRam.setups++;
    return __real_hcd_setup_send(rhport,dev_addr,setup);
}

void __wrap_hcd_port_reset(uint8_t rhport) {                                    // (TinyUSB's is empty on the
    if (keep.switches & SW_SIERESET) hw_set_bits(&usb_hw->sie_ctrl,USB_SIE_CTRL_RESET_BUS_BITS);  // RP2040)
    __real_hcd_port_reset(rhport);
}

// ***************************************************************************************
//
//      TinyUSB's host interrupt, wrapped: it counts connect interrupts, and a data sequence
//      error (TinyUSB panics) becomes a failed transfer, as a time-out is (the transfer's
//      owner sees it fail: a stick transfer is then recovered, usb_storage.cpp). Start
//      switch SW_SEQPANIC: the panic, as before. With NEO_HOST_IRQ_FLASH off it is in RAM,
//      as TinyUSB's own interrupt code then is.
//
// ***************************************************************************************

void RESCUEHostIrq(bool host) {
    hostIrqNext = host;
}

#if NEO_HOST_IRQ_FLASH
#define HOST_IRQ_CODE(f) f
#else
#define HOST_IRQ_CODE(f) __not_in_flash_func(f)
#endif

static uint32_t __attribute__((noinline)) _INJSeqIrq(uint32_t ints) {          // INJ_SEQ (in flash: only
    if ((ints & USB_INTS_BUFF_STATUS_BITS) && (usb_hw->buf_status & 1u) &&      // when armed): a packet of
        (usb_hw->dev_addr_ctrl & 0x7F) == injSeqAddr && (usb_hw->dev_addr_ctrl & 0xF0000) != 0) {   // the
        injSeqAddr = 0;                                                         // stick's transfer is lost,
        hw_clear_bits(&usb_hw->buf_status,1u);                                  // as a sequence error drops it
        ints = usb_hw->ints | USB_INTS_ERROR_DATA_SEQ_BITS;
    }
    return ints;
}

static void HOST_IRQ_CODE(_RESCUEHostIrq)(void) {
    uint32_t ints = usb_hw->ints;
    if (injSeqAddr != 0) ints = _INJSeqIrq(ints);
    if ((ints & USB_INTS_HOST_SOF_BITS) && !(keep.switches & SW_RAWSOF)) {     // TinyUSB switches the shared
        uint32_t a = usb_hw->dev_addr_ctrl;                                     // endpoint at a SOF: not while a
        int why = (usb_hw->sie_ctrl & USB_SIE_CTRL_SEND_SETUP_BITS) ? 0 :       // set-up goes (it would send it
                  (ints & ~USB_INTS_HOST_SOF_BITS) ? 1 : (a != sofAddr) ? 2 : -1;   // again as data), not with
        sofAddr = a;                                                            // other events in the same call
        if (why >= 0) {                                                         // (it may start one first), not
            (void)usb_hw->sof_rd;                                               // a transfer younger than a frame
            if (sofHeld[why] < 0xFFFF) sofHeld[why] = sofHeld[why] + 1;         // (its switch request may be
            ints &= ~USB_INTS_HOST_SOF_BITS;                                    // left over)
            if (ints == 0) return;
        } else if (sofPassed < 0xFFFF) sofPassed = sofPassed + 1;
    }
    if (ints & USB_INTS_HOST_CONN_DIS_BITS) {
        if (connInts < 255) connInts = connInts + 1;
        connSpeed = (usb_hw->sie_status & USB_SIE_STATUS_SPEED_BITS) >> USB_SIE_STATUS_SPEED_LSB;
    }
    if ((ints & USB_INTS_ERROR_DATA_SEQ_BITS) && !(keep.switches & SW_SEQPANIC)) {
        hw_clear_bits(&usb_hw->sie_status,USB_SIE_STATUS_DATA_SEQ_ERROR_BITS);   // (as TinyUSB)
        if (seqErrors < 0xFFFF) seqErrors = seqErrors + 1;
        seqWhere = usb_hw->dev_addr_ctrl;
        hw_set_bits(&usb_hw->intf,USB_INTF_ERROR_RX_TIMEOUT_BITS);              // TinyUSB ends the transfer
        hostIrq();                                                              // as for a time-out
        hw_clear_bits(&usb_hw->intf,USB_INTF_ERROR_RX_TIMEOUT_BITS);
        return;
    }
    hostIrq();
}

void __wrap_irq_add_shared_handler(uint num,irq_handler_t handler,uint8_t order) {
    if (num == USBCTRL_IRQ && hostIrqNext) { hostIrq = handler;handler = _RESCUEHostIrq; }
    __real_irq_add_shared_handler(num,handler,order);
}

void __wrap_irq_remove_handler(uint num,irq_handler_t handler) {
    if (num == USBCTRL_IRQ && hostIrq != NULL && handler == hostIrq) handler = _RESCUEHostIrq;
    __real_irq_remove_handler(num,handler);
}
}

#else

extern "C" bool RESCUEInformation(uint8_t which,uint8_t *p) {                  // Not built in: all 0
    for (int i = 0;i < 8;i++) p[i] = 0;
    return which >= 3 && which <= 31;
}

extern "C" bool RESCUEStartSwitches(uint8_t *p) {
    for (int i = 0;i < 8;i++) p[i] = 0;
    return false;
}

#endif
