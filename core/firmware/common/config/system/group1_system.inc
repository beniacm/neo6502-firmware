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
        7 built in, the failed starts in a row in Parameters:2, Parameters:3 bit 0 this start is still watched, bit 1 API
        calls are watched (one that does not come back in 30 s, and polls nothing, restarts the board: cause 3), and the
        last mark in Parameters:4..7 (two bytes the stage gives, then the USB device address, then the stage). 4: the pc in
        Parameters:0..3 and lr in Parameters:4..7 (for a panic: its text's address and its caller). 5: the marked USB
        device's VID (Parameters:2,3) and PID (Parameters:0,1), and the last USB control request in Parameters:4..7.
        6: the start switches (function 15) in Parameters:0..3, the starts kept in the history in Parameter:4, the board
        restarts the USB recovery has made in a row in Parameter:5, the starts since power on in Parameters:6,7. 7: this
        start so far, as the first half of a history entry. 8..23: the last 8 starts, newest first, 16 bytes each in two
        parts (8 and 9 the newest): how it ended (1 stick mounted, 2 after the USB host started again, 3 after board
        restarts, 4 given up without the stick or devices it had before, 5 nothing missing, 6 PC link, 7 it restarted the
        board to recover, 8 it failed: hard fault, watchdog, hang or panic), the USB devices mounted (for 8: the cause),
        the port's lines (bits 0,1 D+ and D- before its reset, 2,3 during, 4,5 after, bit 6 held in reset through the
        restart, bit 7 reset done), the recovery (bits 0..3 board restarts so far, bit 4 the host started again, bit 5
        the hub's ports switched off and on), the time until the stick mounted in 10 ms ($FFFF: not; for 8: the panic
        text's first two characters, else the pc's low 16 bits), the USB control requests sent (for 8: lr's low 16
        bits), then in the second part the last mark and the last control request (address, request, value). 24: the USB
        host's interrupt in this start: data sequence errors in Parameters:0,1 (each one now fails the transfer instead
        of a panic), stick recoveries that brought the stick back in Parameter:2 and that did not in Parameter:3,
        connect interrupts in Parameter:4, Parameter:5 bits 0,1 the speed at the last of them (0 none, 1 low, 2 full),
        bits 2,3 the line state now, bit 4 the USB controller was in reset when the firmware began (the boot ROM or
        the restart reset it; always so after power on), bit 5 the port was still held in reset then, bit 6 the last
        restart held the port in reset (then held again from the firmware's start to the port reset, history lines
        bit 6), bit 7 the interrupt is wrapped, the device address and endpoint of the last sequence error in
        Parameters:6,7. 25: SOFs kept from TinyUSB's switching of its shared endpoint, as 16 bit counts: while a
        set-up was going out (Parameters:0,1), with other events in the same interrupt (2,3), with a transfer that
        started since the last SOF (4,5), and SOFs let through (6,7). 26..29: r0..r7, two a part, where the last
        restart's hard fault or hang was (0 for other causes). 30, 31: the fault injection (function 15): 30 the armed
        one (kind, argument, starts and tries left; kind 0: none) in Parameters:0..3, the last that fired (kind,
        argument, the low byte of the start count it fired in) in Parameters:4..6 and this start's count in Parameter:7;
        31 what came of it in Parameters:0..3 (kinds 1, 2, 4: the transfer's tries, its result (0 good), the stick
        recoveries that worked so far, then for 1 the recoveries that failed, for 2 1 if the stick was left out, for 4
        the data sequence errors; kind 3: how the start ended (as in the history), the hub ports switched off, the USB
        devices before and while they were off) and the mark when it fired in Parameters:4..7. The emulator gives 0 for
        what it does not have. Sets the error flag for any other number.

    FUNCTION 15 Start Switches
        *DERROR = BLDStartSwitches(DPARAMS) ? 0 : 1;
    DOCUMENTATION
        Switches for the following starts, to find out why USB does not come up after a restart. They are kept through
        restarts and cleared when the power goes. Parameter:0 0 reads them, 1 sets them from Parameters:4..7, 2 clears the
        history of starts (function 14 parts 8..23), 3 arms a fault injection (below). They come back in Parameters:0..3,
        with 1 in Parameter:4 and the armed injection's kind in Parameter:5. Bits: 0 no
        PC link try at start, 1 USB sticks mounted inside the USB callback, 2 no recovery when USB stays silent after a
        restart, 3 no reset of the USB port before the host starts, 4 the start not watched (no restart when it hangs),
        5 a system reset (function 7) leaves the files as they are (does not close them first), 6 a USB data sequence
        error panics (as TinyUSB does), 7 no recovery of a failed stick transfer, 8..11 a wait before the port reset in
        100 ms, 12..15 the port reset's length in 20 ms (0: 50 ms), 16 API calls not watched, 17 the PC link try also
        after a restart that had USB devices (otherwise left out then), 18 a resume (K, 20 ms) before the port reset,
        19 the USB controller resets the port too when it finds a device, 20..23 a wait after the port reset in 100 ms,
        24 no hub port power cycle in the recovery, 25 a system reset does not ask the sticks to write their caches,
        26 the port reset's length in 100 ms steps, 27 a restart of the firmware's own does not hold the port in reset
        until the host starts again, 28 TinyUSB's switching of its shared endpoint at a SOF as it is (unguarded), 29 an
        armed fault injection may fire.
        A fault injection makes a recovery path run, to test it: Parameter:1 its kind (0 none), Parameter:2 its argument,
        Parameters:4..7 $49 $4E $4A $21 ("INJ!", otherwise the error flag is set and nothing is armed). It fires once,
        only with bit 29 set, and is dropped if it has not fired in the 2 starts after this one; the power going clears
        it. 1: the next USB stick transfer fails once (it is recovered: the USB host again, the stick back, the transfer
        made again). 2: the next stick transfer and its repeats get no answer (the time limit, the recoveries, then the
        stick is left out until a restart or it is plugged in again). 3: after the next restart the stick seems not to
        answer for the first 1..3 tries (argument): the recovery steps after a restart (the USB host again, the hub's
        ports off and on, a board restart). 4: a packet of the next stick transfer is lost as by a data sequence error.
        5: the next API call does not come back (the 30 s watch restarts the board). 6, 7: a hard fault (r0..r7 $494E4A30
        to $494E4A37) or a panic at the start's stage given as argument (function 14 part 3's stage byte). What fired and
        what came of it: function 14 parts 30, 31. Sets the error flag if the firmware has none (the emulator).
        