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
#ifdef __cplusplus
}
#endif
static inline void RESCUECommand(uint8_t group,uint8_t function,bool done,uint8_t error) {
    if (rescueStarting) _RESCUECommand(group,function,done,error);              // The kernel's start
}                                                                               // (dispatch.cpp)
#else
#define RESCUE_BUILT 0
static inline void RESCUEMark(int stage) { (void)stage; }
static inline void RESCUEMarkDev(int stage,uint8_t addr,uint16_t info) { (void)stage;(void)addr;(void)info; }
static inline void RESCUEPoll(void) {}
static inline void RESCUEReport(void) {}
static inline void RESCUECommand(uint8_t group,uint8_t function,bool done,uint8_t error) {
    (void)group;(void)function;(void)done;(void)error;
}
#endif

#ifdef __cplusplus
extern "C"
#endif
bool RESCUEInformation(uint8_t which,uint8_t *p);                               // API 1,14 parts 3..5

#endif
