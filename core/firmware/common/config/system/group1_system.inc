// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      group1_system.inc
//      Authors :   Paul Robson (paul@robsons.org.uk)
//      Date :      22nd November 2023
//      Reviewed :  No
//      Purpose :   System group dispatcher.
//
// ***************************************************************************************
// ***************************************************************************************

// ***************************************************************************************
//
//                                  Group 1 (System)
//
// ***************************************************************************************

GROUP 1 System
    FUNCTION 0 DSP Reset
        DSPReset();
    DOCUMENTATION
        Resets the messaging system and component systems. Normally, should not be used.

    FUNCTION 1 Timer
        *((uint32_t *)DPARAMS) = TMRRead(); // (assumes littleendian)
    DOCUMENTATION
        Deposit the value (32-bits) of the 100Hz system timer into Parameters:0..3.

    FUNCTION 2 Key Status
        i1 = DPARAMS[0];
        DPARAMS[0] = (i1 < KBD_MAX_KEYCODE) ? KBDGetStateArray()[i1] : 0;
        DPARAMS[1] = KBDGetModifiers();
    DOCUMENTATION
        Deposits the state of the specified keyboard key into Parameter:0.
        State of keyboard modifiers (Shift/Ctrl/Alt/Meta) is returned in Parameter:1.
        The key which to query is specified in Parameter:0.

    FUNCTION 3 Basic
        MEMLoadBasic();
    DOCUMENTATION
        Loads and allows the execution of BASIC via a indirect jump through address zero.

    FUNCTION 4 Credits
        CONWriteString((char *)whoList);
    DOCUMENTATION
        Print the Neo6502 project contributors (stored in flash memory).

    FUNCTION 5 Serial Status
        SERCheckDataAvailable();
    DOCUMENTATION
        Check the serial port to see if there is a data transmission.

    FUNCTION 6 Locale
        LOCSetLocale(DPARAMS[0],DPARAMS[1]);
    DOCUMENTATION
        Set the locale code specified in Parameters:0,1 as upper-case ASCII letters.
        Parameter:0 takes the first letter and Parameter:1 takes the second letter.

        For example: French (FR) would require Parametr 0 being $46 and Parameter 1 being $52

    FUNCTION 7 System Reset
        ResetSystem();
    DOCUMENTATION
        System Reset. This is a full hardware reset. It resets the RP2040 using the Watchdog timer, and this also resets the 65C02.

    FUNCTION 8 MOS
        *DERROR = MOSExecute(cpuMemory+DSPGetInt16(DCOMMAND,4));
    DOCUMENTATION
        Do a MOS command (a '* command') these are specified in the Wiki as they will be steadily expanded.

    FUNCTION 10 Write character to debug
        FDBWrite(DPARAMS[0]);
    DOCUMENTATION
        Writes a single character to the debug port (the UART on the Pico, or stderr on the emulator). This allows maximum flexibility.
        

    FUNCTION 11 Return Version Information
        DPARAMS[0] = VERSION_MAJOR;
        DPARAMS[1] = VERSION_MINOR;
        DPARAMS[2] = VERSION_PATCH;                
    DOCUMENTATION
        Reads the current version Major.Minor.Patch into Parameters:0..2 These values are guaranteed to be in the range 0.255

    FUNCTION 12 Frame Interrupt
        IRQSetFrameInterrupt(DPARAMS[0] != 0);
    DOCUMENTATION
        If Parameter:0 is non-zero, the 6502's IRQ line is pulled low at the start of every video frame, 60 times
        a second; zero turns this off. The handler, whose address goes in the vector at \$FFFE, must write 0 to
        the control port (\$FF00) before it returns: the line stays low until then. Frames that pass while the
        6502 is held up, up to 8, are each still interrupted, so a 60Hz clock or a music player kept by the
        handler does not lose time.

    FUNCTION 13 Cycles and Time
        u1 = CPUGetCycleCount();
        DPARAMS[0] = u1 & 0xFF;DPARAMS[1] = (u1 >> 8) & 0xFF;DPARAMS[2] = (u1 >> 16) & 0xFF;DPARAMS[3] = u1 >> 24;
        u1 = TMRReadMicroseconds();
        DPARAMS[4] = u1 & 0xFF;DPARAMS[5] = (u1 >> 8) & 0xFF;DPARAMS[6] = (u1 >> 16) & 0xFF;DPARAMS[7] = u1 >> 24;
    DOCUMENTATION
        Reads the number of cycles the 6502 has run into Parameters:0..3, and a clock counting microseconds into
        Parameters:4..7, both 32 bits, low byte first. Time the 6502 spends held up does not count as cycles.
        Together they let a program run at the speed of a slower machine: the 6502 does as many cycles of work
        as the other machine would have, then waits until that machine would have finished.

    FUNCTION 14 Build Information
        *DERROR = BLDInformation(DPARAMS[0],DPARAMS) ? 0 : 1;
    DOCUMENTATION
        Tells which build of the firmware this is, and how much room it has, by Parameter:0 (all values low byte first).
        0: the store's size in bytes in Parameters:0..3, the build switches in Parameters:4,5 (bit 0 own strtod, 1 FatFs
        tiny, 2 sound code in flash, 3 code to flash, 4 simple heap, 5 sound over HDMI, 6 PC link overlay, 7 USB sticks
        mounted outside the USB callbacks, 8 a failed start restarts the board, 12 the USB port is a PC link now, 15 the
        emulator), and the heap left after
        start in Parameters:6,7. 1: the deepest the stacks have been, in bytes: core 0's in Parameters:0,1 and its size in
        Parameters:2,3, core 1's in Parameters:4,5 and its size in Parameters:6,7 (more than the size: it went into the
        spare memory below). 2: DVI line buffers, UART and USB serial adapter receive buffers in 256 bytes, FatFs drives,
        timer pool entries, USB stick logical units, USB serial device and adapter FIFOs in 16 bytes, in Parameters:0..7.
        3..5: why the board restarted before this start, if it did (all 0 if not). 3: the cause in Parameters:0 (1 hard
        fault, 2 watchdog, 3 core 0 hung, 4 panic), Parameters:1 bit 0 the core, bit 1 after the program had started, bit
        7 built in, the failed starts in a row in Parameters:2, Parameters:3 1 while this start is still watched, and the
        last mark in Parameters:4..7 (two bytes the stage gives, then the USB device address, then the stage). 4: the pc in
        Parameters:0..3 and lr in Parameters:4..7 (for a panic: its text's address and its caller). 5: the marked USB
        device's VID (Parameters:2,3) and PID (Parameters:0,1), and the last USB control request in Parameters:4..7.
        The emulator gives 0 for what it does not have. Sets the error flag for any other number.
        