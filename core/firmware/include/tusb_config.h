#ifndef _TUSB_CONFIG_H_
#define _TUSB_CONFIG_H_

#ifdef __cplusplus
 extern "C" {
#endif

//--------------------------------------------------------------------
// COMMON CONFIGURATION
//--------------------------------------------------------------------

// defined by compiler flags for flexibility
#ifndef CFG_TUSB_MCU
  #error CFG_TUSB_MCU must be defined
#endif

#if CFG_TUSB_MCU == OPT_MCU_LPC43XX || CFG_TUSB_MCU == OPT_MCU_LPC18XX || CFG_TUSB_MCU == OPT_MCU_MIMXRT10XX
  #define CFG_TUSB_RHPORT0_MODE       (OPT_MODE_HOST | OPT_MODE_HIGH_SPEED)
#else
  // Port 0 is a USB host (keyboard, stick, serial adapters) or, when a PC is
  // found on it at start-up, a USB device (the PC link). The role is chosen at
  // run time with tusb_rhport_init(), so both stacks are compiled in.
  #define CFG_TUD_ENABLED             1
  #define CFG_TUH_ENABLED             1
#endif

#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS                 OPT_OS_NONE
#endif

// CFG_TUSB_DEBUG is defined by compiler in DEBUG build
// #define CFG_TUSB_DEBUG           0

/* USB DMA on some MCUs can only access a specific SRAM region with restriction on alignment.
 * Tinyusb use follows macros to declare transferring memory so that they can be put
 * into those specific section.
 * e.g
 * - CFG_TUSB_MEM SECTION : __attribute__ (( section(".usb_ram") ))
 * - CFG_TUSB_MEM_ALIGN   : __attribute__ ((aligned(4)))
 */
#ifndef CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_SECTION
#endif

#ifndef CFG_TUSB_MEM_ALIGN
#define CFG_TUSB_MEM_ALIGN          __attribute__ ((aligned(4)))
#endif

//--------------------------------------------------------------------
// CONFIGURATION
//--------------------------------------------------------------------

// Size of buffer to hold descriptors and other data used for enumeration
// Device (PC link): a CDC serial port, and the Pico SDK's reset interface
// (control requests only) so that picotool can reboot into BOOTSEL.
#define CFG_TUD_ENDPOINT0_SIZE      64
#define CFG_TUD_CDC                 1
#ifndef NEO_CDC_BUFSIZE                                                         // (set by the build)
#define NEO_CDC_BUFSIZE             1024
#endif
#define CFG_TUD_CDC_RX_BUFSIZE      NEO_CDC_BUFSIZE
#define CFG_TUD_CDC_TX_BUFSIZE      NEO_CDC_BUFSIZE
#define CFG_TUD_CDC_EP_BUFSIZE      64
#define CFG_TUD_MSC                 0
#define CFG_TUD_HID                 0
#define CFG_TUD_MIDI                0
#define CFG_TUD_VENDOR              0

#define CFG_TUH_ENUMERATION_BUFSIZE 256

#define CFG_TUH_HUB                 1
#define CFG_TUH_CDC                 1 // a USB serial adapter (e.g. ESP32 WiFi bridge)
#define CFG_TUH_CDC_FTDI            1
#define CFG_TUH_CDC_CP210X          1
#define CFG_TUH_CDC_CH34X           1
#define CFG_TUH_CDC_PL2303          1
#ifdef NEO_CDCH_BUFSIZE                                                          // (set by the build; USB
#define CFG_TUH_CDC_RX_BUFSIZE      NEO_CDCH_BUFSIZE                            // flow control holds the
#define CFG_TUH_CDC_TX_BUFSIZE      NEO_CDCH_BUFSIZE                            // rest at the adapter)
#else
#define CFG_TUH_CDC_RX_BUFSIZE      512
#define CFG_TUH_CDC_TX_BUFSIZE      256
#endif
// 115200 8N1 when the adapter is plugged in. The control lines are left alone:
// on ESP32 boards DTR/RTS drive EN and BOOT.
#define CFG_TUH_CDC_LINE_CODING_ON_ENUM { 115200, CDC_LINE_CODING_STOP_BITS_1, CDC_LINE_CODING_PARITY_NONE, 8 }
#define CFG_TUH_HID                 4 // typical keyboard + mouse device can have 3-4 HID interfaces
#define CFG_TUH_MIDI                0 // there will be at most one MIDIStreaming Interface descriptor
#define CFG_TUH_MSC                 1
#ifdef NEO_MSC_MAXLUN
#define CFG_TUH_MSC_MAXLUN          NEO_MSC_MAXLUN  // logical units kept per stick: TinyUSB sets up
#endif                                              // and the firmware mounts LUN 0 only
#define CFG_TUH_VENDOR              0

// max device support (excluding hub device)
#define CFG_TUH_DEVICE_MAX          (CFG_TUH_HUB ? 5 : 1) // hub typically has 4 ports

//------------- HID -------------//
#define CFG_TUH_HID_EPIN_BUFSIZE    64
#define CFG_TUH_HID_EPOUT_BUFSIZE   8  // the firmware sends no HID reports (LEDs go by control requests)

#ifdef __cplusplus
 }
#endif

#endif /* _TUSB_CONFIG_H_ */
