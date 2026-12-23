// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      pclink.cpp
//      Purpose :   PC link: when the RP2040's USB port is plugged into a PC, the
//                  firmware is a USB device instead of a USB host.
//
// ***************************************************************************************
// ***************************************************************************************
//
//      At start-up the port is a USB device for about a second. If a PC talks to
//      it in that time it stays a device, else it becomes the usual USB host.
//
//      As a device it is a CDC serial port (2E8A:000A, as Pico SDK programs are)
//      with the Pico SDK's reset interface, so "picotool reboot -f -u" and
//      "picotool load -f" work without the BOOTSEL button.
//
//      PC -> Neo, on the serial port:
//          any byte but $FF        a key, into the keyboard queue (held back
//                                  while the queue is full)
//          FF 'k' down code mods   a HID key event (key state, e.g. Esc held)
//          FF 'b'                  reboot into BOOTSEL (USB bootloader)
//          FF 'r'                  reset the Neo6502
//          FF 'h'                  hello: answered with FF 'H' and a version
//          FF 'f'                  screen dump: answered with FF 'F', 768 bytes
//                                  of palette (RGB) and 320x240 pixel bytes
//          FF 'd' lenL lenH data   sector data for a disk read
//          FF 'w' status           result of a disk write (0 = ok)
//          FF 's' n0 n1 n2 n3      disk size in 512 byte sectors (0 = none)
//      Neo -> PC:
//          FF 'R' lba(4) count(2)        read sectors
//          FF 'W' lba(4) count(2) data   write sectors
//          FF 'S'                        disk size?
//
//      So the PC can be the storage: it serves a FAT disk image, used as the
//      USB stick would be.
//
// ***************************************************************************************

#include "common.h"
#include "tusb.h"
#include "device/usbd_pvt.h"
#include "pico/bootrom.h"
#include "pico/unique_id.h"
#include "hardware/watchdog.h"
#include "hardware/resets.h"
#include "hardware/structs/usb.h"

#define PCL_VERSION     "1"

static bool pclActive = false;                                                  // Port is a device on a PC.

// ***************************************************************************************
//
//                                  USB descriptors
//
// ***************************************************************************************

enum { ITF_CDC_COMM = 0,ITF_CDC_DATA,ITF_RESET,ITF_TOTAL };

#define EPNUM_CDC_NOTIF     0x81
#define EPNUM_CDC_OUT       0x02
#define EPNUM_CDC_IN        0x82

static const tusb_desc_device_t pclDevice = {
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0200,
    .bDeviceClass       = TUSB_CLASS_MISC,                                      // IAD
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor           = 0x2E8A,                                               // Raspberry Pi
    .idProduct          = 0x000A,                                               // Pico SDK CDC
    .bcdDevice          = 0x0100,
    .iManufacturer      = 1,
    .iProduct           = 2,
    .iSerialNumber      = 3,
    .bNumConfigurations = 1
};

#define RESET_ITF_DESC_LEN  9
#define CONFIG_TOTAL_LEN    (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + RESET_ITF_DESC_LEN)

static const uint8_t pclConfiguration[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_CDC_DESCRIPTOR(ITF_CDC_COMM, 4, EPNUM_CDC_NOTIF, 8, EPNUM_CDC_OUT, EPNUM_CDC_IN, 64),
    // Reset interface: vendor class, subclass 0, protocol 1, no endpoints (as pico_stdio_usb).
    RESET_ITF_DESC_LEN, TUSB_DESC_INTERFACE, ITF_RESET, 0, 0, TUSB_CLASS_VENDOR_SPECIFIC, 0x00, 0x01, 5
};

static const char *pclStrings[] = {
    NULL,                                                                       // 0: language
    "Olimex / Neo6502",                                                         // 1: manufacturer
    "Neo6502 PC link",                                                          // 2: product
    NULL,                                                                       // 3: serial = flash ID, as
                                                                                // in BOOTSEL, so picotool finds us
    "Neo6502 serial",                                                           // 4: CDC
    "Reset",                                                                    // 5: reset interface
};

extern "C" uint8_t const *tud_descriptor_device_cb(void) {
    return (uint8_t const *)&pclDevice;
}

extern "C" uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return pclConfiguration;
}

extern "C" uint16_t const *tud_descriptor_string_cb(uint8_t index,uint16_t langid) {
    static uint16_t desc[32];
    (void)langid;
    uint8_t count;
    if (index == 0) {
        desc[1] = 0x0409;count = 1;                                             // English
    } else {
        if (index >= sizeof(pclStrings)/sizeof(pclStrings[0])) return NULL;
        const char *s = pclStrings[index];
        static char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
        if (index == 3) { pico_get_unique_board_id_string(serial,sizeof(serial));s = serial; }
        count = 0;
        while (s[count] != '\0' && count < 31) { desc[1+count] = s[count];count++; }
    }
    desc[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2*count + 2));
    return desc;
}

//
//      The reset interface, as the Pico SDK's: a class driver of our own claims
//      it (else configuring the device fails), and picotool's vendor requests
//      to it reboot: 1 = into BOOTSEL, 2 = restart.
//
static void _resetInit(void) { }
static bool _resetDeinit(void) { return true; }
static void _resetReset(uint8_t rhport) { (void)rhport; }

static uint16_t _resetOpen(uint8_t rhport,tusb_desc_interface_t const *itf,uint16_t max_len) {
    (void)rhport;
    if (itf->bInterfaceClass != TUSB_CLASS_VENDOR_SPECIFIC || itf->bInterfaceSubClass != 0x00 ||
        itf->bInterfaceProtocol != 0x01) return 0;
    return (max_len >= sizeof(tusb_desc_interface_t)) ? sizeof(tusb_desc_interface_t) : 0;
}

static bool _resetControl(uint8_t rhport,uint8_t stage,tusb_control_request_t const *request) {
    (void)rhport;
    if (stage != CONTROL_STAGE_SETUP) return true;
    if (request->wIndex != ITF_RESET) return false;
    if (request->bRequest == 0x01) reset_usb_boot(0,0);
    if (request->bRequest == 0x02) { watchdog_enable(1,1);while (true) {} }
    return false;
}

static bool _resetXfer(uint8_t rhport,uint8_t ep,xfer_result_t result,uint32_t n) {
    (void)rhport;(void)ep;(void)result;(void)n;
    return true;
}

static const usbd_class_driver_t resetDriver = {
    .name = "RESET",.init = _resetInit,.deinit = _resetDeinit,.reset = _resetReset,
    .open = _resetOpen,.control_xfer_cb = _resetControl,.xfer_cb = _resetXfer,
    .xfer_isr = NULL,.sof = NULL
};

extern "C" usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *count) {
    *count = 1;
    return &resetDriver;
}

//
//      "1200 baud touch" as on Arduino boards: also reboots into BOOTSEL.
//
extern "C" void tud_cdc_line_coding_cb(uint8_t itf,cdc_line_coding_t const *coding) {
    (void)itf;
    if (coding->bit_rate == 1200) reset_usb_boot(0,0);
}

// ***************************************************************************************
//
//                              Start-up: device or host ?
//
// ***************************************************************************************

bool PCLIsActive(void) {
    return pclActive;
}

//
//      NEO_PCL_OVERLAY: the device side's RAM code and data and the host side's data are at
//      the same addresses (linker_pcl/section_default_data.incl). The device side is set up
//      there before the device starts, the host side cleared before the host starts.
//
#if NEO_PCL_OVERLAY
extern "C" uint8_t __pcl_start[],__pcl_code_end[],__pcl_code_load[],__pcl_end[],__usbhost_end[];

static void _PCLOverlay(bool device) {
    if (device) {
        memcpy(__pcl_start,__pcl_code_load,__pcl_code_end - __pcl_start);
        memset(__pcl_code_end,0,__pcl_end - __pcl_code_end);
    } else {
        memset(__pcl_start,0,__usbhost_end - __pcl_start);
    }
}
#else
static void _PCLOverlay(bool device) {}
#endif

extern "C" size_t NEOHeapLeft(void);

//
//      Before the host starts, the port is reset (SE0, 50 ms by default), driven through the
//      PHY's direct control: TinyUSB's port reset does nothing on the RP2040, so a hub that
//      was set up before a restart (it stays powered) would keep its address and not answer
//      at address 0. The line states before, during and after (bit 0 D+, bit 1 D-; bit 6:
//      held in reset through the restart, bit 7: reset done) go to the start's history.
//      A restart of the firmware's own holds the port in reset until here (PCLPortHold,
//      rescue.cpp). Start switches (rescue.h): a wait before it, its length (20 or 100 ms
//      steps), none, a resume (K) first, a wait after it.
//
static const uint32_t pclOverride = USB_USBPHY_DIRECT_OVERRIDE_TX_DIFFMODE_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_TX_FSSLEW_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_TX_PD_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_RX_PD_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_DM_PULLDN_EN_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_DP_PULLDN_EN_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_DP_PULLUP_EN_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_DM_PULLUP_OVERRIDE_EN_BITS;
static const uint32_t pclDrive = USB_USBPHY_DIRECT_OVERRIDE_TX_DM_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_TX_DP_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_TX_DM_OE_OVERRIDE_EN_BITS |
                        USB_USBPHY_DIRECT_OVERRIDE_TX_DP_OE_OVERRIDE_EN_BITS;
static const uint32_t pclListen = USB_USBPHY_DIRECT_TX_FSSLEW_BITS |           // Receivers on, pull-downs
                        USB_USBPHY_DIRECT_DP_PULLDN_EN_BITS | USB_USBPHY_DIRECT_DM_PULLDN_EN_BITS;
static const uint32_t pclBoth = USB_USBPHY_DIRECT_TX_DP_OE_BITS | USB_USBPHY_DIRECT_TX_DM_OE_BITS;

void PCLPortHold(void) {                                                        // SE0 until the next start's
    usb_hw->phy_direct = pclListen | pclBoth;                                   // port reset (any context)
    usb_hw->phy_direct_override = pclOverride | pclDrive;
}

static uint8_t _PCLLines(void) {
    uint32_t d = usb_hw->phy_direct;
    return ((d & USB_USBPHY_DIRECT_RX_DP_BITS) ? 1 : 0) | ((d & USB_USBPHY_DIRECT_RX_DM_BITS) ? 2 : 0);
}

static void _PCLBusReset(void) {
    uint32_t sw = RESCUESwitches();
    uint8_t lines;
    uint32_t len = SW_RESETLEN(sw) ? SW_RESETLEN(sw) * ((sw & SW_RESETLONG) ? 100 : 20) : 50;
    bool held = RESCUEParked() && (usb_hw->phy_direct_override & pclDrive) == pclDrive;
    if (held) {                                                                 // Still in reset from before
        lines = _PCLLines() | 0x40;                                             // the restart (SE0 expected)
        RESCUEMark(RS_BUS_RESET);
        busy_wait_us(1000);
        lines |= _PCLLines() << 2;
        busy_wait_ms(len > 10 ? len - 1 : 9);
    } else {
        if (SW_SETTLE(sw) != 0) busy_wait_ms(SW_SETTLE(sw) * 100);
        reset_block(RESETS_RESET_USBCTRL_BITS);                                 // (hcd_init resets it again)
        unreset_block_wait(RESETS_RESET_USBCTRL_BITS);
        usb_hw->muxing = USB_USB_MUXING_TO_PHY_BITS | USB_USB_MUXING_SOFTCON_BITS;
        usb_hw->phy_direct = pclListen;
        usb_hw->phy_direct_override = pclOverride;
        busy_wait_us(1000);
        lines = _PCLLines();                                                    // A device there: J (D+)
        if (!(sw & SW_NORESET) || (sw & SW_RESUME)) {
            RESCUEMark(RS_BUS_RESET);
            if (sw & SW_RESUME) {                                               // Resume: K (D- high) 20 ms
                usb_hw->phy_direct = pclListen | pclBoth | USB_USBPHY_DIRECT_TX_DM_BITS;
                usb_hw->phy_direct_override = pclOverride | pclDrive;
                busy_wait_ms(20);
            }
            usb_hw->phy_direct = pclListen | pclBoth;
            usb_hw->phy_direct_override = pclOverride | pclDrive;               // Both low: SE0
            busy_wait_us(1000);
            lines |= _PCLLines() << 2;
            busy_wait_ms((sw & SW_NORESET) ? 1 : len - 1);                      // (resume only: its end, 2 ms)
        }
    }
    if (usb_hw->phy_direct_override & pclDrive) {
        usb_hw->phy_direct = pclListen;                                         // Let go
        usb_hw->phy_direct_override = pclOverride;
        busy_wait_us(2000);
        lines |= (_PCLLines() << 4) | 0x80;
    }
    if (SW_AFTER(sw) != 0) busy_wait_ms(SW_AFTER(sw) * 100);
    usb_hw->phy_direct_override = 0;
    usb_hw->phy_direct = 0;
    RESCUELines(lines);
#if NEO_BOOT_TRACE
    CONWriteString("[port %02x]",(unsigned)lines);
#endif
}

static void _PCLHostStart(void) {
    const tusb_rhport_init_t host = { .role = TUSB_ROLE_HOST,.speed = TUSB_SPEED_FULL };
    _PCLBusReset();
    RESCUEHostIrq(true);                                                        // (its interrupt is wrapped)
    tusb_rhport_init(0,&host);RESCUEMark(RS_HOST);
    RESCUEHostStarted();
}

void PCLHostRestart(void) {                                                     // Everything on the port goes,
    tuh_deinit(0);                                                              // then it is found again
    _PCLHostStart();
}

void PCLInitialise(void) {
    static bool done = false;                                                   // Once: API 1,0 (DSPReset) comes
    if (done) return;                                                           // here again, and USB is running
    done = true;                                                                // (the overlay would clear it)
    const tusb_rhport_init_t device = { .role = TUSB_ROLE_DEVICE,.speed = TUSB_SPEED_FULL };
#if NEO_BOOT_TRACE
    CONWriteString("[heap %u] 1",(unsigned)NEOHeapLeft());                      // Marks: where a start stops
#endif
    uint32_t sw = RESCUESwitches();                                             // No PC link try: a start
    if ((sw & SW_NOPROBE) ||                                                    // switch, or USB devices were
        (!(sw & SW_PROBE) && (RESCUEUSBExpected() != 0 || RESCUEParked()))) {   // there before this restart,
        _PCLOverlay(false);                                                     // or the port is held in reset
        _PCLHostStart();
        return;
    }
    _PCLOverlay(true);
#if NEO_BOOT_TRACE
    CONWrite('2');
#endif
    RESCUEMark(RS_DEVICE);tusb_rhport_init(0,&device);RESCUEMark(RS_DEVICE_UP);
#if NEO_BOOT_TRACE
    CONWrite('3');
#endif
    absolute_time_t until = make_timeout_time_ms(1000);                         // A PC talks within a second
    while (!tud_connected() && !time_reached(until)) tud_task();
#if NEO_BOOT_TRACE
    CONWrite(tud_connected() ? '4' : '5');CONWrite('\r');
#endif
    if (tud_connected()) {
        pclActive = true;
        until = make_timeout_time_ms(3000);                                     // Let it finish enumerating
        while (!tud_mounted() && !time_reached(until)) tud_task();
        if (!tud_mounted()) reset_usb_boot(0,0);                                // A PC, but it could not set us
                                                                                // up: let it flash us instead.
        RESCUEMark(RS_PCLINK);CONWriteString("PC link\r");
    } else {
        tud_deinit(0);                                                          // No PC: the usual USB host
        _PCLOverlay(false);                                                     // (the device side is gone)
        _PCLHostStart();
    }
}

// ***************************************************************************************
//
//                                  Sending to the PC
//
// ***************************************************************************************

static bool pclWrite(const uint8_t *data,uint32_t size) {
    absolute_time_t until = make_timeout_time_ms(2000);
    while (size > 0) {
        if (!tud_cdc_connected() || time_reached(until)) return false;          // Nobody listening
        uint32_t n = tud_cdc_write_available();
        if (n == 0) { tud_cdc_write_flush();tud_task();continue; }
        if (n > size) n = size;
        n = tud_cdc_write(data,n);
        data += n;size -= n;
        until = make_timeout_time_ms(2000);
    }
    tud_cdc_write_flush();
    return true;
}

static bool pclPacket(uint8_t type,const uint8_t *data,uint32_t size) {
    uint8_t head[2] = { 0xFF,type };
    return pclWrite(head,2) && (size == 0 || pclWrite(data,size));
}

// ***************************************************************************************
//
//                                  Input from the PC
//
// ***************************************************************************************

static uint8_t *diskBuffer = NULL;                                              // Where sector data goes
static uint32_t diskWanted = 0,diskGot = 0;                                     // Bytes expected / received
static int16_t  diskStatus = -1;                                                // Write result (-1 waiting)
static int32_t  diskSize = -1;                                                  // Size answer (-1 waiting)
static bool     dumpWanted = false;

static uint8_t  inCommand = 0;                                                  // Command after FF, 0 = none
static uint8_t  inArgs[8];
static uint8_t  inArgCount = 0;
static bool     inEscape = false;
static uint8_t  heldKeys[256];                                                  // Keys the keyboard queue had
static uint16_t heldIn = 0,heldOut = 0;                                         // no room for, in order
static uint32_t inDataLeft = 0;                                                 // Bytes of 'd' data still to come

static uint8_t _PCLArgsNeeded(uint8_t c) {
    switch(c) {
        case 'k': return 3;
        case 'd': return 2;
        case 'w': return 1;
        case 's': return 4;
    }
    return 0;
}

static void _PCLCommand(void) {
    switch(inCommand) {
        case 'k': KBDEvent(inArgs[0],inArgs[1],inArgs[2]);break;
        case 'b': reset_usb_boot(0,0);break;
        case 'r': watchdog_enable(1,1);while (true) {}
        case 'h': pclPacket('H',(const uint8_t *)PCL_VERSION,1);break;
        case 'f': dumpWanted = true;break;
        case 'd': inDataLeft = inArgs[0] | (inArgs[1] << 8);break;
        case 'w': diskStatus = inArgs[0];break;
        case 's': diskSize = inArgs[0] | (inArgs[1] << 8) | (inArgs[2] << 16) | (inArgs[3] << 24);break;
    }
}

//
//      Take what has arrived. Keys the keyboard queue has no room for wait in
//      heldKeys, so commands behind them (a reset, a screen dump, disk data) still
//      come through. Only when that is full too do keys wait in the serial
//      buffer, unless a disk transfer is waiting behind them: then they are lost.
//
static void _PCLKey(uint8_t b,bool keysMayDrop) {
    if (heldIn == heldOut && KBDQueueHasRoom()) { KBDInsertQueue(b);return; }
    if ((uint16_t)(heldIn - heldOut) < sizeof(heldKeys)) { heldKeys[heldIn++ % sizeof(heldKeys)] = b;return; }
    (void)keysMayDrop;                                                          // Full: lost
}

static void _PCLProcessInput(bool keysMayDrop) {
    uint8_t b;
    while (heldIn != heldOut && KBDQueueHasRoom())                              // Held keys first
        KBDInsertQueue(heldKeys[heldOut++ % sizeof(heldKeys)]);
    while (tud_cdc_available()) {
        if (inDataLeft > 0) {                                                   // Sector data
            tud_cdc_read(&b,1);
            if (diskBuffer != NULL && diskGot < diskWanted) diskBuffer[diskGot] = b;
            diskGot++;inDataLeft--;
            continue;
        }
        if (!inEscape && inCommand == 0) {
            if (!tud_cdc_peek(&b)) break;
            if (b != 0xFF && (uint16_t)(heldIn - heldOut) >= sizeof(heldKeys) && !keysMayDrop) break;	// Hold keys back
        }
        tud_cdc_read(&b,1);
        if (inCommand != 0) {                                                   // Arguments
            inArgs[inArgCount++] = b;
            if (inArgCount == _PCLArgsNeeded(inCommand)) { _PCLCommand();inCommand = 0; }
        } else if (inEscape) {                                                  // Command letter
            inEscape = false;inCommand = b;inArgCount = 0;
            if (_PCLArgsNeeded(b) == 0) { _PCLCommand();inCommand = 0; }
        } else if (b == 0xFF) {
            inEscape = true;
        } else {
            _PCLKey(b,keysMayDrop);                                             // A key
        }
    }
}

static void _PCLScreenDump(void) {                                              // The palette 16 colours at a
    uint8_t rgb[48];                                                            // time (the stack is small)
    if (!pclPacket('F',NULL,0)) return;
    for (int c = 0;c < 256;c += 16) {
        for (int i = 0;i < 16;i++) GFXGetPalette(c+i,&rgb[i*3],&rgb[i*3+1],&rgb[i*3+2]);
        if (!pclWrite(rgb,sizeof(rgb))) return;
    }
    pclWrite(gMode.graphicsMemory,320*240);
}

//
//      Polled with the keyboard, every few milliseconds.
//
void PCLSync(void) {
    tud_task();
    _PCLProcessInput(false);
    if (dumpWanted) { dumpWanted = false;_PCLScreenDump(); }
}

// ***************************************************************************************
//
//                              The PC as a disk
//
// ***************************************************************************************

static bool _PCLWait(bool (*done)(void),uint32_t ms) {
    absolute_time_t until = make_timeout_time_ms(ms);
    while (!done()) {
        if (time_reached(until) || !tud_cdc_connected()) return false;
        tud_task();
        _PCLProcessInput(true);
        RESCUEPoll();                                                           // (a wait with a limit)
    }
    return true;
}

static bool _PCLReadDone(void) { return diskGot >= diskWanted && inDataLeft == 0; }
static bool _PCLWriteDone(void) { return diskStatus >= 0; }

static void _PCLPutLBA(uint8_t *p,uint32_t lba,uint16_t count) {
    p[0] = lba;p[1] = lba >> 8;p[2] = lba >> 16;p[3] = lba >> 24;
    p[4] = count;p[5] = count >> 8;
}

//
//      Size in sectors, 0 if the PC serves no disk. neolink.py also sends it on
//      its own when it opens the port. The first time, ask every half second
//      for up to 8 s, as the PC program may still be starting.
//
uint32_t PCLDiskSize(void) {
    static bool first = true;
    if (!pclActive) return 0;
    if (diskSize >= 0) return (uint32_t)diskSize;
    uint32_t tries = first ? 16 : 1;
    first = false;
    while (tries-- > 0 && diskSize < 0) {
        if (tud_cdc_connected()) pclPacket('S',NULL,0);
        absolute_time_t until = make_timeout_time_ms(500);
        while (diskSize < 0 && !time_reached(until)) {                          // Listen, port open or not
            tud_task();
            _PCLProcessInput(true);
            RESCUEPoll();
        }
    }
    return (diskSize > 0) ? (uint32_t)diskSize : 0;
}

bool PCLDiskRead(uint8_t *buffer,uint32_t lba,uint32_t count) {
    while (count > 0) {                                                         // At most 32 KB a request
        uint16_t n = (count > 64) ? 64 : count;
        uint8_t req[6];_PCLPutLBA(req,lba,n);
        diskBuffer = buffer;diskWanted = n * 512;diskGot = 0;
        bool ok = pclPacket('R',req,6) && _PCLWait(_PCLReadDone,3000);
        diskBuffer = NULL;
        if (!ok) return false;
        buffer += n * 512;lba += n;count -= n;
    }
    return true;
}

bool PCLDiskWrite(const uint8_t *buffer,uint32_t lba,uint32_t count) {
    while (count > 0) {
        uint16_t n = (count > 64) ? 64 : count;
        uint8_t req[6];_PCLPutLBA(req,lba,n);
        diskStatus = -1;
        bool ok = pclPacket('W',req,6) && pclWrite(buffer,n * 512) && _PCLWait(_PCLWriteDone,3000);
        if (!ok || diskStatus != 0) return false;
        buffer += n * 512;lba += n;count -= n;
    }
    return true;
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//
// ***************************************************************************************
