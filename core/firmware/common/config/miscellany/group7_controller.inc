// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      group7_controller.inc
//      Authors :   Paul Robson (paul@robsons.org.uk)
//                  Bill Auger
//      Date :      22nd November 2023
//      Reviewed :  No
//      Purpose :   Dispatcher for controllers.
//
// ***************************************************************************************
// ***************************************************************************************

// ***************************************************************************************
//
//                                  Group 7 (Controller)
//
// ***************************************************************************************

GROUP 7 Controller

    FUNCTION 1 Read Default Controller
        *DPARAMS = KBDKeyboardController();
        for (int n = 0;n < GMPGetControllerCount();n++) {
            *DPARAMS |= GMPReadDigitalController(n) & 0xFF;
        }

    DOCUMENTATION
        This reads the status of the base controller into Parameter:0, and is a compatibility API call.

        The base controller is the keyboard keys (these are WASD+OPKL or Arrow Keys+ZXCV) or the gamepad controller buttons. Either works.

        The 8 bits of the returned byte are the following buttons, most significant first :

        Y X B A Down Up Right Left

    FUNCTION 2 Read Controller Count
        *DPARAMS = GMPGetControllerCount();

    DOCUMENTATION
        This returns the number of game controllers plugged in to the USB System into Parameter:0. This does not include the keyboard based controller, only physical controller hardware.

    FUNCTION 3 Read Controller
        *DERROR = DPARAMS[0] > GMPGetControllerCount();
        if (*DERROR == 0) {
            if (DPARAMS[0] == 0) {
                *((uint32_t *)DPARAMS) = KBDKeyboardController();
            } else {
                *((uint32_t *)DPARAMS) = GMPReadDigitalController(DPARAMS[0]-1);
            }
        }
        
    DOCUMENTATION
        This returns a specific controller status. Controller 0 is the keyboard controller, Controllers 1 upwards are those physical USB devices.

        This returns a 32 bit value in Parameters:0..3 which currently is compatible with function 1, but allows for expansion.

        The 8 bits of the returned byte are the following buttons, most significant first :

        Y X B A Down Up Right Left

    FUNCTION 4 Read Raw Report
        {
            uint16_t address = DSPGetInt16(DCOMMAND,4);
            *DERROR = (address > 0x10000-GMP_RAW_SIZE) ? 1 : 0;
            if (*DERROR == 0) GMPReadRawReport(cpuMemory+address);
        }

    DOCUMENTATION
        This copies the last report of a USB HID device that is neither keyboard nor mouse (a game controller, with or without a driver) to the 22 bytes at the address in Parameters:0,1, as it came, to see what an unknown controller sends.

        Byte 0 is the length of the report (0: none yet; at most 16 are kept), bytes 1,2 the maker's number (VID), bytes 3,4 the model's (PID), byte 5 counts the reports, and the report is from byte 6.

        A controller with a driver gives in function 3, above the 8 bits, what else its driver reads (for the pad 0079:0006 its buttons 5 to 12 in bits 8 to 15).
