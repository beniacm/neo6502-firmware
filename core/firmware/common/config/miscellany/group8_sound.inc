// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      group8_sound.inc
//      Authors :   Paul Robson (paul@robsons.org.uk)
//                  Bill Auger
//      Date :      22nd November 2023
//      Reviewed :  No
//      Purpose :   Sound dispatcher
//
// ***************************************************************************************
// ***************************************************************************************

// ***************************************************************************************
//
//                                  Group 8 (Sound)
//
// ***************************************************************************************

GROUP 8 Sound
    FUNCTION 1 Reset Sound
        SNDResetAll();
    DOCUMENTATION
        Reset the sound system. This empties all channel queues and silences all channels immediately.

    FUNCTION 2 Reset Channel
        *DERROR = SNDResetChannel(*DPARAMS);
    DOCUMENTATION
        Reset the sound channel specified in Parameter:0.

    FUNCTION 3 Beep
        SNDStartup();
    DOCUMENTATION
        Play the startup beep immediately.

    FUNCTION 4 Queue Sound
        su.frequency = DSPGetInt16(DCOMMAND,5);
        su.timeCS = DSPGetInt16(DCOMMAND,7);
        su.slide = DSPGetInt16(DCOMMAND,9);
        su.type = 0;
        su.volume = 100;
        *DERROR = SNDPlay(DPARAMS[0],&su);
    DOCUMENTATION
        Queue a sound. Refer to Section \#\ref{sound} "Sound" for details.

        The parameters are : Channel, Frequency Low, Frequency High, Duration Low, Duration High, Slide Low, Slide High and Source.

    FUNCTION 5 Play Sound
        *DERROR = SFXPlay(DPARAMS[0],DPARAMS[1]);
    DOCUMENTATION
        Play the sound effect specified in Parameter:1 on the channel specified in Parameter:0 immediately, clearing the channel queue.

    FUNCTION 6 Sound Status
        i1 = SNDGetNoteCount(DPARAMS[0]);
        DPARAMS[0] = i1 & 0xFF;
        *DERROR = (i1 < 0) ? 1 : 0;
    DOCUMENTATION
        Deposit in Parameter:0 the number of notes outstanding before silence in the queue of the channel specified in Parameter:0, including the current playing sound, if any.

    FUNCTION 7 Queue Sound Extended
        su.frequency = DSPGetInt16(DCOMMAND,5);
        su.timeCS = DSPGetInt16(DCOMMAND,7);
        su.slide = DSPGetInt16(DCOMMAND,9);
        su.type = DCOMMAND[11];
        su.volume = DCOMMAND[12] * 127 / 100;
        *DERROR = SNDPlay(DPARAMS[0],&su);
    DOCUMENTATION
        Queue a sound. Refer to Section \#\ref{sound} "Sound" for details. This is an extension of call 4 to support different waveform types and volumes. The source parameter is no longer used.

        The parameters are : Channel, Frequency Low, Frequency High, Duration Low, Duration High, Slide Low, Slide High, Sound Type and Sound Volume. All these 
        are 16 bit parameters except the sound type and volume, and the channel number.

    FUNCTION 8 Get Channel Count
        DPARAMS[0] = SNDGetChannelCount();
    DOCUMENTATION
        This returns the number of channels in Parameter #0

    FUNCTION 9 Retro Sound
        *DERROR = RSDSetRegisters(DSPGetInt16(DCOMMAND,4));
    DOCUMENTATION
        Plays one bit sound, as old machines made it, from 13 bytes of registers at the address in Parameters:0,1
        (0 turns it off). The audio code reads them at every sample, so a program changes the sound by storing
        into them. +0 mode: 0 silent, 1 pattern, 2 stream. +1 pattern, shifted out top bit first, round and round
        (the PET's VIA shift register). +2,3 pattern bit time in microseconds. +4,5 stream address and +6,7 stream
        bytes left: the bytes are played top bit first, and the address and count move on as they go; set the
        count to 0 before changing the address. +8,9 stream bit time in microseconds: while non-zero the stream
        clock runs in every mode, counting bits in +10,11, so a program can keep time with it; the stream is heard
        only in mode 2. +12 volume, 0 to 127.

    FUNCTION 10 HDMI Sound
        DPARAMS[0] = SNDHdmiSound(DPARAMS[0],DPARAMS+1);
    DOCUMENTATION
        Sends the sound over HDMI as well, to a monitor or television with speakers: Parameter:0 is 1 for on, 0 for off,
        and any other value leaves it as it is. Returns in Parameter:0 what it is set to, 1 or 0. It is off when the
        machine starts, and the setting is not kept: off, the picture is a plain DVI signal, which every monitor takes,
        and a monitor that knows no HDMI (DVI only) may lose the picture while it is on. The change is made when the next
        frame begins, and the sound from the audio socket stays as it is. While it is on the display has a little less
        time for each line: in modes 8 and 9 fewer objects fit on a line before some are dropped (a line of mode 8 has
        6080 clocks for 6700, a line of mode 9 8823 for 9900). Returns also, for testing: in Parameters:1,2 how often
        the samples ran out, in Parameters:3,4 the samples that were dropped, in Parameters:5,6 the longest time of
        the display's interrupt in clocks (only in firmware built to measure it, otherwise 0). The emulator has no
        HDMI sound and returns 0.

    FUNCTION 11 Buzzer
        DPARAMS[0] = SNDBuzzer(DPARAMS[0]);
    DOCUMENTATION
        Switches the sound from the audio socket and the board's buzzer: Parameter:0 is 0 for off, 1 for on, and any
        other value leaves it as it is. Returns in Parameter:0 what it is set to, 1 or 0. It is on when the machine
        starts, and the setting is not kept. Off, the notes still play (their timing and the HDMI sound are as before),
        only the output is silent: for sound over HDMI alone, or for quiet. The emulator returns 1 and changes nothing.

