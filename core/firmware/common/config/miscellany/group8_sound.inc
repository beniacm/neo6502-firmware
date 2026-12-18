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

    FUNCTION 12 Voice Play
        *DERROR = SNDVoicePlay(DPARAMS);
    DOCUMENTATION
        Starts a note on one of the eight voices at once. Parameter:0 is the voice, 0 to 7, or 255 for a voice that
        is free (or else the quietest that a playing song does not use): the voice taken is returned there.
        Parameters:1,2 are the pitch, a note number with a fraction in the low byte (60.0 is middle C, 69.0 is 440 Hz),
        Parameter:3 the loudness, 0 to 127, Parameter:4 the pan, signed (-128 left, 0 middle, 127 right), and
        Parameters:5,6,7 the address of an instrument (low, high, bank), all 0 for a plain square wave. The first
        four voices are also the four channels of the functions above.

        An instrument is 16 bytes, read when the note starts: +0 wave (0 pulse, 1 noise, 2 triangle, 3 sawtooth,
        4 samples); +1 attack (high nibble) and decay (low), +2 sustain level (high nibble) and release (low), all
        as in the SID sound chip; +3 pulse width of 256 (0: square); +4,5 pulse width swing and its speed in 1/16 Hz;
        +6,7,8 vibrato depth in 1/16 semitone, speed in 1/4 Hz and delay in 10 ms; +9 arpeggio (two nibbles, semitones
        above the note for the second and third step) and +10 its step time in ms; +11,12 pitch sweep, signed, in
        1/16 semitone a second; +13 pan, signed; +14 loudness (0: 255); +15 zero. An instrument of samples goes on:
        +16,17,18 address of the samples (signed bytes; low, high, bank), +19,20,21 their number, +22,23,24 where
        the loop starts ($FFFFFF: played once), +25,26 the samples a second that sound as note 60, +27 zero.
        Banks: 0 is 6502 memory, 1 or $90 the graphics RAM, 2 and 3 or $80 and $81 the display memory, $A0 on the
        flash store. A note sounds until it is released (function 13), its samples end or its sustain level is 0.

    FUNCTION 13 Voice Release
        *DERROR = SNDVoiceRelease(DPARAMS[0]);
    DOCUMENTATION
        Lets go the note of the voice in Parameter:0, or of every voice for 255: it dies away at its release rate.

    FUNCTION 14 Voice Set
        *DERROR = SNDVoiceSet(DPARAMS[0],DPARAMS[1],DSPGetInt16(DCOMMAND,6));
    DOCUMENTATION
        Changes the sounding note of the voice in Parameter:0. Parameter:1 says what: 0 its pitch, 1 its loudness,
        2 its pan. Parameters:2,3 are the new value.

    FUNCTION 15 Song
        *DERROR = SNDSong(DPARAMS);
    DOCUMENTATION
        Plays music by itself, also while the 6502 is busy or waiting for a file. Parameter:0 is 0 to stop, 1 to play
        the song at the address in Parameters:1,2,3 (low, high, bank), 2 to pause, 3 to go on, and anything else to
        ask only. Returns in Parameter:0 0 for stopped, 1 for playing, 2 for paused, in Parameters:1,2 the ticks
        played and in Parameter:3 the last marker the song passed. A voice the song uses can still be given a note
        by a program: the song is silent on that voice until the note has ended.

        A song is one block: +0,1 'N','S'; +2 1; +3 number of instruments; +4,5 tempo in ticks a minute; +6,7 offset
        of a table with the offset of each instrument; +8..23 the offset of each voice's part, 0 for a voice left
        alone. Offsets count from the start of the song. A part is a row of commands: $00-$7F a note (60 is middle
        C) of the current length; $80-$BF set the length to 1..64 ticks; $C0 a rest; $C1 the note goes on for another
        length; $C2 n length n; $C3 i instrument; $C4 v loudness; $C5 p pan; $C6 n repeat n times (0: for ever) up
        to $C7; $C8 o go to offset o; $C9 o call the part at offset o, which ends with $CA; $CB t tempo; $CC s
        transpose by s semitones; $CD q release each note after q/8 of its length (8: not at all); $CE m marker;
        $CF d detune by d/256 semitone; $FF the end.

    FUNCTION 16 Sound Settings
        SNDSettings(DPARAMS);
    DOCUMENTATION
        Parameter:0 sets the volume of all sound, 0 to 254 (128 when the machine starts; a single voice at full
        loudness then takes a third of the range, and what does not fit is clipped), 255 leaves it. Returns it in
        Parameter:0, and in Parameter:1 a bit for each voice that is sounding. Parameters:2 and 3 return the time
        the sound takes for one sample, as the mean and the longest since this was last asked, in units of 32 system
        clocks (a sample has 246 of them); the emulator returns 0.
