// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      usbdriver.cpp
//      Authors :   Tsvetan Usunov (Olimex)
//                  Paul Robson (paul@robsons.org.uk)
//                  Sascha Schneider
//                  Angel Sancho
//      Date :      20th November 2023
//      Reviewed :  No
//      Purpose :   USB interface and HID->Event mapper.
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include "tusb.h"
#include "interface/kbdcodes.h"
#include "interface/mouse.h"

#include "GamepadController.h"

#include <cstdint>

// ***************************************************************************************
//
//                          Process USB HID Keyboard Report
//
//                  This converts it to a series of up/down key events
//
// ***************************************************************************************

static int8_t lastReport[KBD_MAX_KEYCODE] = { 0 };                              // state at last HID report
                                                                                // (-1, 0, 1)

static volatile bool resetWanted = false;                                       // Ctrl+Alt+AltGr seen

static void usbProcessReport(uint8_t const *report) {

    for (int i = 0;i < KBD_MAX_KEYCODE;i++) lastReport[i] = -lastReport[i];     // So if -ve was present last time.
    for (int i = 2;i < 8;i++) {                                                 // Scan the key press array.        
        uint8_t key = report[i];
        if (key >= KEY_KP1 && key < KEY_KP1+10) {                               // Numeric keypad numbers will work.
            key = key - KEY_KP1 + KEY_1;
        }
        // if (key == KEY_102ND) key = KEY_BACKSLASH;                           // Non US /| mapped.

        if ((report[0] & REBOOT_KEYS) == REBOOT_KEYS) {                         // Ctrl+Alt+AltGr: reset, from
            resetWanted = true;                                                 // KBDSync (closing the files
        }                                                                       // uses USB: not in this callback)
        
        if (key != 0 && key < KBD_MAX_KEYCODE) {                                // If key is down, and not too high.
            if (lastReport[key] == 0) KBDEvent(1,key,report[0]);                // It wasn't down before so key press.
            lastReport[key] = 1;                                                // Flag it as now being down.
        }
    } 

    for (int i = 0;i < KBD_MAX_KEYCODE;i++) {                                   // Any remaining -ve keys are up actions.
        if (lastReport[i] < 0) {
            KBDEvent(0,i,0);                                                    // Flag going up.
            lastReport[i] = 0;                                                  // Mark as now up
        }
    }
}

static void usbProcessMouseReport(uint8_t const *report, uint16_t len) {
    if(len < 3) return;
    MSEOffsetPosition(report[1], report[2]);
    MSEUpdateButtonState(report[0]);

    if(len < 4) return;
    MSEUpdateScrollWheel(report[3]);
}

// ***************************************************************************************
//
//                              USB Callback functions
//
// ***************************************************************************************

static GamepadController gamepad_controller;

// ***************************************************************************************
//
//      The last report of a HID device that is neither keyboard nor mouse, as it came,
//      with or without a driver: to see what an unknown pad sends.
//      +0 its length (up to 16), +1,2 maker (VID), +3,4 model (PID), +5 a count of
//      reports, +6.. the report.
//
// ***************************************************************************************

static uint8_t rawReport[GMP_RAW_SIZE] = { 0 };

void GMPReadRawReport(uint8_t *target) {
    memcpy(target,rawReport,GMP_RAW_SIZE);
}

static void usbKeepRawReport(uint8_t dev_addr,uint8_t const *report,uint16_t len) {
    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(dev_addr, &vid, &pid);
    if (len > GMP_RAW_SIZE-6) len = GMP_RAW_SIZE-6;
    rawReport[0] = len;
    rawReport[1] = vid & 0xFF;rawReport[2] = vid >> 8;
    rawReport[3] = pid & 0xFF;rawReport[4] = pid >> 8;
    rawReport[5]++;
    memset(rawReport+6,0,GMP_RAW_SIZE-6);
    memcpy(rawReport+6,report,len);
}

void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t instance, uint8_t const* desc_report, uint16_t desc_len) {
    RESCUEMarkDev(RS_HID_MOUNT,dev_addr,(instance << 8) | tuh_hid_interface_protocol(dev_addr, instance));
    uint16_t vid, pid;
    tuh_vid_pid_get(dev_addr, &vid, &pid);

    switch(tuh_hid_interface_protocol(dev_addr, instance)) {

    case HID_ITF_PROTOCOL_KEYBOARD:
        break;

    case HID_ITF_PROTOCOL_MOUSE:
        MSEEnableMouse();
        break;

    case HID_ITF_PROTOCOL_NONE:
        gamepad_controller.add(vid, pid, dev_addr, instance, desc_report, desc_len);
        break;
    }
    tuh_hid_receive_report(dev_addr, instance);
}

void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t instance) {
    gamepad_controller.remove(dev_addr, instance);                              // Forget it if it was a gamepad.
    if (tuh_hid_interface_protocol(dev_addr, instance) == HID_ITF_PROTOCOL_KEYBOARD) {
        static const uint8_t noKeys[8] = { 0 };
        usbProcessReport(noKeys);                                               // Release any keys held down.
    }
}

void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t instance, uint8_t const* report, uint16_t len) {

    switch(tuh_hid_interface_protocol(dev_addr, instance)) {
    case HID_ITF_PROTOCOL_KEYBOARD:
        {
            uint8_t keys[8] = { 0 };                                            // Boot report is 8 bytes, zero pad
            memcpy(keys, report, len < sizeof(keys) ? len : sizeof(keys));      // a short one rather than read past it.
            usbProcessReport(keys);
        }
        break;

    case HID_ITF_PROTOCOL_MOUSE:
        usbProcessMouseReport(report, len);
        break;

    case HID_ITF_PROTOCOL_NONE:
        usbKeepRawReport(dev_addr, report, len);
        gamepad_controller.update(dev_addr, instance, report, len);
        break;
    }
    tuh_hid_receive_report(dev_addr, instance);
}

// ***************************************************************************************
//
//                               Keyboard initialisation
//
// ***************************************************************************************


void KBDInitialise(void) {
    for (int i = 0;i < KBD_MAX_KEYCODE;i++) lastReport[i] = 0;                  // No keys currently known
    PCLInitialise();                                                            // USB host, or device on a PC
}

// ***************************************************************************************
//
//                            Gamepad Controller information
//
// ***************************************************************************************

uint8_t GMPGetControllerCount(void) {
    return gamepad_controller.getCount();
}

uint32_t GMPReadDigitalController(uint8_t index) {
    return gamepad_controller.readDigital(index);
}

// ***************************************************************************************
//
//                                  Keyboard polling
//
// ***************************************************************************************

void __time_critical_func(KBDSync)(void) {
    RESCUEPoll();
    if (PCLIsActive()) {                                                        // Device on a PC
        PCLSync();
    } else {
      if (tuh_task_event_ready()) tuh_task_ext(0, false);
      STOPoll();                                                                // A stick to mount, outside the callbacks
      if (resetWanted) ResetSystem();
    }
    
    KBDCheckTimer();
    
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//		 13-03-26     Optimized tuh_task call
//		 30-11-26     Unplug removes gamepads and releases keys; short keyboard reports padded.
//
// ***************************************************************************************
