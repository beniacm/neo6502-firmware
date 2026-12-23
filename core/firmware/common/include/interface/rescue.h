// ***************************************************************************************
//
//      rescue.h: a start that dies or hangs restarts the board (NEO_SELFHEAL, on), or goes
//      to the USB boot loader (NEO_RESCUE, bring-up images), and the next start says where
//      it stopped (sources/hardware/rescue.cpp). Without them (and in the emulator) the
//      marks and hooks are nothing.
//
//      A mark is stage << 24 | USB device address << 16 | 16 bits that the stage gives.
//
// ***************************************************************************************

#ifndef _RESCUE_H
#define _RESCUE_H

#include <stdint.h>
#include <stdbool.h>

#define RS_START        1                                                       // Stages: the start
#define RS_MAIN         2
#define RS_MEMORY       3
#define RS_VIDEO        4
#define RS_CORE1        5
#define RS_CORE1_UP     6
#define RS_BOOTLINE     7
#define RS_DEVICE       8                                                       // PC link: device mode
#define RS_DEVICE_UP    9
#define RS_PCLINK       10
#define RS_HOST         11                                                      // host mode started
#define RS_STORE_DONE   12                                                      // the storage wait left
#define RS_STORE_WAIT   13                                                      // and entered
#define RS_MOUNT        14                                                      // a stick mounted: entered,
#define RS_MOUNT_DONE   15                                                      // left (info: FatFs result)
#define RS_BASIC        16                                                      // the kernel loads BASIC (1,3)
#define RS_BASIC_DONE   17
#define RS_AUTOEXEC     18                                                      // and autoexec.neo (3,2)
#define RS_AUTOEXEC_DONE 19                                                     // (info: error)
#define RS_RUNNING      20                                                      // the program has started
#define RS_BACKOFF      21                                                      // waiting after failed starts
#define RS_BUS_RESET    22                                                      // the USB port reset, host to start
#define RS_LADDER_HOST  23                                                      // nothing found: USB host again
#define RS_LADDER_BOOT  24                                                      // still nothing: board restarted
#define RS_LADDER_GIVE  25                                                      // given up: on without it
#define RS_API          26                                                      // in an API call (info: group << 8 | function)
#define RS_RECOVER      27                                                      // a stick transfer failed: USB again
#define RS_LADDER_POWER 28                                                      // nothing: the hub's ports off and on

#define RS_USB_DEVICE   0x20                                                    // USB: device descriptor read
#define RS_USB_CONFIG   0x21                                                    // configuration descriptor read
#define RS_USB_OPEN     0x22                                                    // a class driver's open: entered,
#define RS_USB_OPENED   0x23                                                    // left (info: driver << 12 |
#define RS_USB_SETCFG   0x24                                                    // interface << 8 | class), its
#define RS_USB_SETCFGD  0x25                                                    // set config entered and left
#define RS_USB_MOUNT    0x26                                                    // all configured (info: drivers)
#define RS_USB_UNMOUNT  0x27
#define RS_HID_MOUNT    0x28                                                    // (info: instance << 8 | protocol)
#define RS_CDC_MOUNT    0x29                                                    // (info: CDC index)
#define RS_MSC_MOUNT    0x2A
#define RS_MSC_INQUIRY  0x2B                                                    // (info: SCSI status)

//
//      Start switches (API 1,15), kept through restarts, cleared when the power goes:
//
#define SW_NOPROBE      0x0001                                                  // no PC link try at start
#define SW_NODEFER      0x0002                                                  // sticks mounted in the callback
#define SW_NOLADDER     0x0004                                                  // no recovery when USB stays silent
#define SW_NORESET      0x0008                                                  // no port reset before the host
#define SW_NOWATCH      0x0010                                                  // the start is not watched
#define SW_NOCLOSE      0x0020                                                  // a reset leaves the files open
#define SW_SEQPANIC     0x0040                                                  // a data sequence error panics
#define SW_NORECOVER    0x0080                                                  // a failed stick transfer: no USB again
#define SW_SETTLE(s)    (((s) >> 8) & 0xF)                                      // wait before the host, x 100 ms
#define SW_RESETLEN(s)  (((s) >> 12) & 0xF)                                     // port reset x 20 ms (0: 50 ms)
#define SW_NOAPIWATCH   0x00010000                                              // API calls are not watched
#define SW_PROBE        0x00020000                                              // PC link try also when USB expected
#define SW_RESUME       0x00040000                                              // resume (K, 20 ms) before the port reset
#define SW_SIERESET     0x00080000                                              // root port reset by the controller too
#define SW_AFTER(s)     (((s) >> 20) & 0xF)                                     // wait after the port reset, x 100 ms
#define SW_NOPOWER      0x01000000                                              // ladder: no hub port power cycle
#define SW_NOSYNC       0x02000000                                              // a reset: no stick cache flush first
#define SW_RESETLONG    0x04000000                                              // port reset length in 100 ms steps
#define SW_NOPARK       0x08000000                                              // a restart leaves the port as it is
#define SW_RAWSOF       0x10000000                                              // TinyUSB's SOF switching unguarded
#define SW_INJECT       0x20000000                                              // an armed fault injection may fire

//
//      Fault injection (API 1,15 Parameter:0 3, with INJ_MAGIC in Parameters:4..7 and
//      SW_INJECT set): one at a time, once, kept through 2 restarts at most, gone at power
//      off. What fired and what came of it: API 1,14 parts 30, 31.
//
#define INJ_MAGIC       0x214A4E49u                                             // "INJ!"
#define INJ_STICK_FAIL  1                                                       // the next stick transfer fails once
#define INJ_STICK_SILENT 2                                                      // the next stick transfer, and its
                                                                                // repeats, get no answer
#define INJ_SILENT      3                                                       // after the next restart the stick
                                                                                // seems silent for 1..3 tries
#define INJ_SEQ         4                                                       // a data sequence error in the next
                                                                                // stick transfer's data
#define INJ_API_HANG    5                                                       // the next API call never returns
#define INJ_FAULT       6                                                       // a hard fault at a start's stage
#define INJ_PANIC       7                                                       // a panic at a start's stage
#define INJ_LAST        7

#define OUT_STICK       1                                                       // How a start ended (history):
#define OUT_STICK_HOST  2                                                       // the stick mounted at once, after
#define OUT_STICK_BOOT  3                                                       // the host restarted, after board
#define OUT_GIVEN_UP    4                                                       // restarts; none though expected;
#define OUT_PLAIN       5                                                       // none and none expected; PC link;
#define OUT_PCLINK      6                                                       // this start restarted the board
#define OUT_RESTARTING  7                                                       // (ladder); it failed (fault, hang:
#define OUT_FAILED      8                                                       // the cause in the next byte)

#if (defined(NEO_RESCUE) && NEO_RESCUE) || (defined(NEO_SELFHEAL) && NEO_SELFHEAL)
#define RESCUE_BUILT 1
#ifdef __cplusplus
extern "C" {
#endif
extern volatile uint8_t rescueStarting;                                         // Armed: the start is watched
void RESCUEMark(int stage);
void RESCUEMarkDev(int stage,uint8_t addr,uint16_t info);
void RESCUEPoll(void);
void RESCUEReport(void);
void _RESCUECommand(uint8_t group,uint8_t function,bool done,uint8_t error);
uint32_t RESCUESwitches(void);
void RESCUELines(uint8_t lines);                                                // port lines around its reset
void RESCUEHostStarted(void);
uint8_t RESCUEUSBExpected(void);                                                // bit 0 a stick, bit 1 a device
uint8_t RESCUEDevices(void);                                                    // USB devices mounted now
bool RESCUELadder(void);                                                        // True: the host started again
void RESCUEStickMounted(void);
void RESCUEUSBDone(bool stick,bool pclink);
void RESCUEHostIrq(bool host);                                                  // the next USB interrupt is the host's
bool RESCUEParked(void);                                                        // the last restart held the port in reset
void RESCUERecovered(bool ok);                                                  // a stick recovery, and how it went
uint8_t RESCUEInjectStick(uint8_t addr);                                        // a stick transfer: the injection
void RESCUEInjectDone(uint8_t tries,uint8_t result,bool dead);                  // that fires on it, and its end
bool RESCUEInjectSilent(void);                                                  // the stick seems silent (start)
extern volatile uint8_t rescueApi;                                              // API calls are watched
#ifdef __cplusplus
}
#endif
static inline void RESCUECommand(uint8_t group,uint8_t function,bool done,uint8_t error) {
    if (rescueStarting | rescueApi) _RESCUECommand(group,function,done,error);  // The kernel's start, and
}                                                                               // each API call (dispatch.cpp)
#else
#define RESCUE_BUILT 0
static inline void RESCUEMark(int stage) { (void)stage; }
static inline void RESCUEMarkDev(int stage,uint8_t addr,uint16_t info) { (void)stage;(void)addr;(void)info; }
static inline void RESCUEPoll(void) {}
static inline void RESCUEReport(void) {}
static inline void RESCUECommand(uint8_t group,uint8_t function,bool done,uint8_t error) {
    (void)group;(void)function;(void)done;(void)error;
}
static inline uint32_t RESCUESwitches(void) { return 0; }
static inline void RESCUELines(uint8_t lines) { (void)lines; }
static inline void RESCUEHostStarted(void) {}
static inline uint8_t RESCUEUSBExpected(void) { return 0; }
static inline uint8_t RESCUEDevices(void) { return 0; }
static inline bool RESCUELadder(void) { return false; }
static inline void RESCUEStickMounted(void) {}
static inline void RESCUEUSBDone(bool stick,bool pclink) { (void)stick;(void)pclink; }
static inline void RESCUEHostIrq(bool host) { (void)host; }
static inline bool RESCUEParked(void) { return false; }
static inline void RESCUERecovered(bool ok) { (void)ok; }
static inline uint8_t RESCUEInjectStick(uint8_t addr) { (void)addr;return 0; }
static inline void RESCUEInjectDone(uint8_t tries,uint8_t result,bool dead) { (void)tries;(void)result;(void)dead; }
static inline bool RESCUEInjectSilent(void) { return false; }
#endif

#ifdef __cplusplus
extern "C"
#endif
bool RESCUEInformation(uint8_t which,uint8_t *p);                               // API 1,14 parts 3..31
#ifdef __cplusplus
extern "C"
#endif
bool RESCUEStartSwitches(uint8_t *p);                                           // API 1,15

#endif
