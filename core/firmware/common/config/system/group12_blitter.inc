// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      group12_blitter.inc
//      Authors :   Paul Robson (paul@robsons.org.uk)
//      Date :      24th March 2024
//      Reviewed :  No
//      Purpose :   Blitter type functionality
//
// ***************************************************************************************
// ***************************************************************************************

// ***************************************************************************************
//
//                                  Group 12 (Blitter)
//
// ***************************************************************************************

GROUP 12 Blitter
    FUNCTION 1 Blitter Busy

        DPARAMS[0] = 0;
    DOCUMENTATION
        Returns a non zero value in Parameter:0 if the blitter/DMA system is currently transferring data, used to check availability and transfer completion.

    FUNCTION 2 Simple Blit Copy
        *DERROR = BLTSimpleCopy(DPARAMS[0],DSPGetInt16(DCOMMAND,5),DPARAMS[3],DSPGetInt16(DCOMMAND,8),DSPGetInt16(DCOMMAND,10));

    DOCUMENTATION
        Copy Parameters:6,7 bytes of internal memory from Parameter:0:Parameters:1,2 to Parameter:3:Parameters:4,5. Sets error flag if the transfer is not
        possible (e.g. illegal write addresses). The upper 8 bits of the address are : 6502 RAM (00) VideoRAM (80,81) Graphics RAM(90)
        the whole store (82,83: store address 0 up, see function 7) and the flash store (A0 up, read only, see function 5)

        
    FUNCTION 3 Complex Blit Copy
        *DERROR = BLTComplexCopy(DPARAMS[0],DSPGetInt16(DCOMMAND,5),DSPGetInt16(DCOMMAND,7));

    DOCUMENTATION
        Copy a source rectangular area to a destination rectangular area.
        It's oriented toward copying graphics data, but can be used as a more general-purpose memory mover.
        The source and target areas may be different formats, and the copy will convert the data on the fly.
        For example, you can expand 4bpp source graphics (two pixels per byte) into the 1 pixel per byte framebuffer.
        However, the blitting is byte-oriented. So the source width is always rounded down to the nearest full byte.

            Parameter  (0) is the blit action:

                           0 = copy
                           1 = copymasked - copy, but only where src is not the transparent value.
                           2 = solidmasked - set target to constant solid value, but only where src is not the transparent value.
                           See below for transparent/solid values.

            Parameters (1,2) address of the source rectangle data.

            Parameters (3,4) address of the target rectangle data.

            The source and target rectangle data is laid out in memory as follows:

                0-2     24 bit address to copy from/to (address is address:page:0)

                3       pad byte (must be zero)

                4-5     Stride, in bytes. This is the value to add to the address to get from one line to the next.
                        Used for both source and target.
                        For example:
                        - if blitting to the screen, a stride of screen width (320) would get to the next line.
                        - a zero source stride would repeat a single line for the whole copy.
                        - A negative target stride would draw from the bottom upward.

                6       data format
                        0: bytes. Supported for both source and target.
                        1: pairs of 4-bit values (nibbles). Source only.
                        2: 8 single-bit values. Source only.
                        3: high nibble. Target only.
                        4: low nibble. Target only.

                7       A constant to use as the "transparent" value for BLTACT_MASK and BLTACT_SOLID. Source only. Not used in target.

                8       A constant to use as the "solid" value for BLTACT_SOLID. Source only. Not used in target.

                9       Height. The number of lines to copy.
                        Source only. Not used in target.
                        The copy is driven by the source height.

                10-11   Width. The number of values to copy for each line.
                        Source only. Not used in target.
                        The copy is driven by the source width.

    FUNCTION 4 Blit Image
        *DERROR = BLTImage(DPARAMS[0], (DPARAMS[1] | DPARAMS[2] << 8),(DPARAMS[3] | DPARAMS[4] << 8), (DPARAMS[5] | DPARAMS[6] << 8), DPARAMS[7]);

    DOCUMENTATION
        Blits an image from memory onto the screen. The image will be clipped, so it's safe to blit partly (or fully) offscreen-images.

            Parameter  (0) is the blit action (see function 3, Complex Blit):

            Parameters (1,2) address of the source rectangle data.

            Parameters (3,4) x pixel coordinate on screen (signed 16 bit)

            Parameters (5,6) y pixel coordinate on screen (signed 16 bit)

            Parameter  (7) destination format, determines how framebuffer will be written:
                        0: write to whole byte.
                        1: unsupported
                        2: unsupported
                        3: write to high nibble only.
                        4: write to low nibble only.

        NOTE: clipping operates at byte resolution on the source data. So, for example, if you blit a 1-bit image (format 2) to an x-position of -2, then the whole first byte will be skipped leaving 6 empty pixels on the left. Same happens on the right - either the whole source byte is used, or it'll be skipped.

    FUNCTION 5 Write Flash Store
        *DERROR = BLTWriteFlash(DPARAMS[0],DSPGetInt16(DCOMMAND,5),DPARAMS[3],DSPGetInt16(DCOMMAND,8));

    DOCUMENTATION
        The flash store is the part of the flash chip that the firmware does not use. It keeps its contents without power and when the
        firmware is updated. The blitter reads it as pages A0 up (functions 2,3). This function writes a block of 4096 bytes
        from Parameter:0:Parameters:1,2 to Parameter:3:Parameters:4,5, which must be a multiple of 4096 in the flash store. Sets the error
        flag if it could not. The display is black and everything stops for about a tenth of a second. Flash wears out after about
        100,000 writes of a block, so it is for installing things; a block that already has these contents is not written.

    FUNCTION 6 Flash Store Size
        DPARAMS[0] = (FLSStore() != NULL) ? FLASH_STORE_SIZE / 65536 : 0;

    DOCUMENTATION
        Returns the size of the flash store in 64k pages (from page A0) in Parameter:0, 0 if there is none.

    FUNCTION 7 Store Write
        *DERROR = STRTransfer(STORE_WRITE,DSPGetInt16(DPARAMS,0),DPARAMS[2] | (DPARAMS[3] << 8) | (DPARAMS[4] << 16),DSPGetInt16(DPARAMS,5));
    DOCUMENTATION
        The store is one block of memory, 128k (store addresses 0 to 1FFFF) unless the firmware was built with less (function 10
        says), holding the video RAM (0..12BFF, pages 80,81), the graphics objects (12C00..1ABFF, page 90) and after them the rest
        (21504 bytes at 128k, from 1AC00), which only functions 7 to 10 and the blitter's pages 82,83 (the whole store from 0)
        reach. This function copies
        Parameters:5,6 bytes of 6502 memory from Parameters:0,1 to the store at Parameters:2,3,4. Sets the error flag, and changes
        nothing, if either range does not fit in its memory or the 6502 range meets the control block.

    FUNCTION 8 Store Read
        *DERROR = STRTransfer(STORE_READ,DSPGetInt16(DPARAMS,0),DPARAMS[2] | (DPARAMS[3] << 8) | (DPARAMS[4] << 16),DSPGetInt16(DPARAMS,5));
    DOCUMENTATION
        Copies Parameters:5,6 bytes from the store at Parameters:2,3,4 to 6502 memory at Parameters:0,1. Errors as function 7.

    FUNCTION 9 Store Swap
        *DERROR = STRTransfer(STORE_SWAP,DSPGetInt16(DPARAMS,0),DPARAMS[2] | (DPARAMS[3] << 8) | (DPARAMS[4] << 16),DSPGetInt16(DPARAMS,5));
    DOCUMENTATION
        Exchanges Parameters:5,6 bytes of 6502 memory at Parameters:0,1 with the store at Parameters:2,3,4. Errors as function 7.
        The 6502 is held meanwhile and runs on with the new memory, from the instruction after the write to the control port:
        a range that holds that instruction continues in what was swapped in.

    FUNCTION 10 Store Range
        {
            uint32_t start,end;
            *DERROR = STRRange(DPARAMS[0],&start,&end);
            DSPSetInt32(DPARAMS,0,start);DSPSetInt32(DPARAMS,4,end);
        }
    DOCUMENTATION
        Returns a range of the store, from Parameters:0..3 up to (not including) Parameters:4..7, chosen by Parameter:0.
        0: the whole store. 1: what is free now, after the graphics objects of the loaded .gfx graphics (as their header says).
        2: what is always free, the part after the graphics objects (functions 7 to 10, blitter pages 82,83). 3: the video RAM from 0 that the display does not use in
        the mode it is in now (none for the 320x240 screen, the part below the tables in modes 7 and 8, all in mode 9); what a
        program keeps there itself is not counted. Sets the error flag for any other number.

