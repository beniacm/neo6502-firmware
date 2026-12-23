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
//      Nothing here uses the heap, the store, the PC link overlay or the alarm pool; the
//      display only to report.
//
// ***************************************************************************************

#include "common.h"
#include "interface/rescue.h"

#if RESCUE_BUILT

#include <stdint.h>
#include <stdbool.h>
#include "hardware/watchdog.h"
#include "hardware/structs/watchdog.h"
#include "hardware/structs/sio.h"
#include "hardware/structs/timer.h"
#include "hardware/timer.h"
#include "hardware/irq.h"
#include "pico/bootrom.h"
#include "tusb.h"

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
#define CAP_US      60000000ull

#define R_MAGIC     0x5E5C0E50u                                                 // NEO_RESCUE: for picotool
#define R_MIRROR    ((volatile uint32_t *)0x2003FF00u)

typedef struct {                                                                // Not cleared at start
    uint32_t vidpid;                                                            // the marked device's VID:PID
    uint32_t setup;                                                             // last control request:
    uint32_t setups;                                                            // address << 24 | request << 16
    uint32_t sp,xpsr;                                                           // | value, and how many
} HEALRAM;
static HEALRAM __uninitialized_ram(healRam);

static struct {                                                                 // What the last start left
    uint32_t s0,lr,mark,pc,vidpid,setup,setups,sp;
} seen;

volatile uint8_t rescueStarting = 0;
static int alarmNum = -1;
static uint64_t started,handover;
static uint8_t kernelStage = 0;                                                 // 1: BASIC loaded, 2: in 3,2
static uint8_t drivers[CFG_TUH_DEVICE_MAX+CFG_TUH_HUB+1];                        // Drivers opened, by address

extern "C" {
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

// ***************************************************************************************
//
//                              The watch: watchdog and alarm
//
// ***************************************************************************************

static void _RESCUEAlarm(void);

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
    rescueStarting = 0;
}

static void _RESCUEStarted(void) {                                              // The program runs
    _RESCUEOff();
    if (alarmNum >= 0) {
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
    healRam.sp = sp;healRam.xpsr = xpsr;
#if NEO_RESCUE
    volatile uint32_t *m = R_MIRROR;
    uint32_t mark = watchdog_hw->scratch[2];
    m[1] = cause;m[2] = core;m[3] = mark;m[4] = pc;m[5] = lr;m[6] = sp;m[7] = xpsr;
    m[8] = R_MAGIC ^ cause ^ mark ^ pc;m[0] = R_MAGIC;
    __real_rom_reset_usb_boot(0,0);
#else
    __real_watchdog_reboot(0,0,0);                                              // A normal start, now
    while (true) {}
#endif
}

void __attribute__((noreturn)) RESCUEFault(uint32_t pc,uint32_t lr,uint32_t sp,uint32_t xpsr) {
    RESCUEGo(C_FAULT,pc,lr,sp,xpsr);                                            // (lay_kernel.S)
}

void __attribute__((noreturn,used)) _RESCUEHang(uint32_t *frame) {              // Where core 0 was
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
        "ldr  r1, 3f\n"
        "bx   r1\n"
        ".align 2\n"
        "3:\n"
        ".word _RESCUEHang\n");
}

void __attribute__((noreturn)) __wrap_panic(const char *fmt,...) {
    uint32_t here;
    RESCUEGo(C_PANIC,(uint32_t)fmt,(uint32_t)__builtin_return_address(0),(uint32_t)&here,0);
}

static void __attribute__((constructor(101))) _RESCUEStart(void) {
    uint32_t s0 = watchdog_hw->scratch[0];
    if ((s0 & S_MASK) != S_MAGIC) {
        s0 = S_MAGIC;                                                           // Power on: nothing before
    } else if ((s0 & (S_ARMED|S_RECORD)) == S_ARMED &&
               (watchdog_hw->reason & WATCHDOG_REASON_TIMER_BITS) != 0) {       // The watchdog went off
        uint32_t count = (s0 >> 8) & 0xFF;
        if (count < 255) count++;
        s0 = S_MAGIC | (count << 8) | (C_WATCHDOG << 4) | S_RECORD;
        watchdog_hw->scratch[1] = 0;watchdog_hw->scratch[3] = 0;
        healRam.sp = healRam.xpsr = 0;
    }
    if (s0 & S_RECORD) {
        seen.s0 = s0;seen.lr = watchdog_hw->scratch[1];seen.mark = watchdog_hw->scratch[2];
        seen.pc = watchdog_hw->scratch[3];seen.vidpid = healRam.vidpid;seen.setup = healRam.setup;
        seen.setups = healRam.setups;seen.sp = healRam.sp;
    }
    healRam.vidpid = healRam.setup = healRam.setups = 0;
    watchdog_hw->scratch[2] = RS_START << 24;
    watchdog_hw->scratch[0] = (s0 & 0xFF00) | S_MAGIC | S_ARMED;                // The count goes on
    started = time_us_64();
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

void RESCUEMark(int stage) {
    watchdog_hw->scratch[2] = (uint32_t)stage << 24;
}

void RESCUEMarkDev(int stage,uint8_t addr,uint16_t info) {
    watchdog_hw->scratch[2] = ((uint32_t)stage << 24) | ((uint32_t)addr << 16) | info;
    uint16_t vid,pid;
    if (addr != 0 && tuh_vid_pid_get(addr,&vid,&pid)) healRam.vidpid = ((uint32_t)vid << 16) | pid;
}

void RESCUEPoll(void) {
    if (!rescueStarting) return;
    uint64_t now = time_us_64();
    if (now - started > CAP_US ||                                               // BASIC loaded and nothing
        (kernelStage == 1 && now - handover > 2000000ull)) {                    // more: it is running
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
        if (group == 1 && function == 3) { kernelStage = 1;handover = time_us_64();RESCUEMark(RS_BASIC_DONE); }
        else if (kernelStage == 2 && autoexec) { RESCUEMarkDev(RS_AUTOEXEC_DONE,0,error);_RESCUEStarted(); }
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
        "autoexec loaded","running","waiting" };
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
        CONWriteString(" last request dev %u %02x/%04x of %u\r",(unsigned)(seen.setup >> 24),
                       (unsigned)((seen.setup >> 16) & 0xFF),(unsigned)(seen.setup & 0xFFFF),
                       (unsigned)seen.setups);
        watchdog_hw->scratch[0] &= ~S_RECORD;
    }
    if (rescueStarting && count >= 3) {                                         // Slower after failed starts
        uint32_t wait = (count - 2) * 5;
        if (wait > 60) wait = 60;
        CONWriteString("%u failed starts in a row: waiting %u s\r",(unsigned)count,(unsigned)wait);
        RESCUEMark(RS_BACKOFF);
        uint64_t until = time_us_64() + wait * 1000000ull;
        while (time_us_64() < until) { _RESCUEFeed();sleep_us(10000); }
        started = time_us_64();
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
            p[3] = rescueStarting;
            _RESCUESet32(p+4,seen.s0 ? seen.mark : 0);
            return true;
        case 4:
            _RESCUESet32(p,seen.pc);_RESCUESet32(p+4,seen.lr);
            return true;
        case 5:
            _RESCUESet32(p,seen.vidpid);_RESCUESet32(p+4,seen.setup);
            return true;
    }
    return false;
}

// ***************************************************************************************
//
//      The firmware's own watchdog uses, reboots and the boot loader: no failure
//
// ***************************************************************************************

void __wrap_watchdog_enable(uint32_t delay_ms,bool pause_on_debug) {
    _RESCUEOff();
    __real_watchdog_enable(delay_ms,pause_on_debug);
}
void __wrap_watchdog_reboot(uint32_t pc,uint32_t sp,uint32_t delay_ms) {
    _RESCUEOff();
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
}

void tuh_umount_cb(uint8_t daddr) {
    RESCUEMarkDev(RS_USB_UNMOUNT,daddr,0);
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
}

#else

extern "C" bool RESCUEInformation(uint8_t which,uint8_t *p) {                             // Not built in: all 0
    for (int i = 0;i < 8;i++) p[i] = 0;
    return which >= 3 && which <= 5;
}

#endif
