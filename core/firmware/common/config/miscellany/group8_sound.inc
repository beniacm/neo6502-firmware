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

