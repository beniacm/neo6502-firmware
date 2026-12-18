// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      group5_graphics.inc
//      Authors :   Paul Robson (paul@robsons.org.uk)
//                  Bill Auger
//      Date :      22nd November 2023
//      Reviewed :  No
//      Purpose :   Graphics dispatcher.
//
// ***************************************************************************************
// ***************************************************************************************

// ***************************************************************************************
//
// Group 5 (Graphics)
//
// ***************************************************************************************

GROUP 5 Graphics
    FUNCTION 1 Set Defaults
        GFXSetDefaults(DCOMMAND);
    DOCUMENTATION
        Configure the global graphics system settings.
        Not all parameters are relevant for all graphics commands; but all parameters will be set by this command. So mind their values.
        Refer to Section "Graphics Settings" for details.

        The parameters are And, Or, Fill Flag, Extent, and Flip. Bit 0 of flip sets the horizontal flip, Bit 1 sets the vertical flip.

    FUNCTION 2 Draw Line
        GFXGraphicsCommand(2,DCOMMAND);
    DOCUMENTATION
        Draw a line between the screen coordinates specified in  Parameters:0,1,Parameters:2,3 (begin X,Y) and Parameters:4,5,Parameters:6,7 (end X,Y).

    FUNCTION 3 Draw Rectangle
        GFXGraphicsCommand(3,DCOMMAND);
    DOCUMENTATION
        Draw a rectangle spanning the screen coordinates specified in  Parameters:0,1,Parameters:2,3 (corner X,Y) and Parameters:4,5,Parameters:6,7 (opposite corner X,Y).

    FUNCTION 4 Draw Ellipse
        GFXGraphicsCommand(4,DCOMMAND);
    DOCUMENTATION
        Draw an ellipse spanning the screen coordinates specified in  Parameters:0,1,Parameters:2,3 (corner  X,Y) and Parameters:4,5,Parameters:6,7 (opposite corner X,Y).

    FUNCTION 5 Draw Pixel
        GFXGraphicsCommand(5,DCOMMAND);
    DOCUMENTATION
        Draw a single pixel at the screen coordinates specified in Parameters:0,1,Parameters:2,3 (X,Y).

    FUNCTION 6 Draw Text
        GFXGraphicsCommand(6,DCOMMAND);
    DOCUMENTATION
        Draw the length-prefixed string of text stored at the memory location specified in Parameters:4,5 at the screen character cell specified in Parameters:0,1,Parameters:2,3 (X,Y).

    FUNCTION 7 Draw Image
        GFXGraphicsCommand(7,DCOMMAND);
    DOCUMENTATION
        Draw the image with image ID in Parameter:4 at the screen coordinates Parameters:0,1,Parameters:2,3 (X,Y). The extent and flip settings influence this command.

    FUNCTION 8 Draw Tilemap
        *DERROR = TMPDrawTileMap(DCOMMAND);
    DOCUMENTATION
        Draw the current tilemap at the screen coordinates specified in Parameters:0,1,Parameters:2,3 (top-left X,Y) and Parameters:4,5,Parameters:6,7 (bottom-right X,Y) using current graphics settings.

    FUNCTION 32 Set Palette
        GFXSetPalette(DPARAMS[0],DPARAMS[1],DPARAMS[2],DPARAMS[3]);
    DOCUMENTATION
        Set the palette colour at the index spcified in Parameter:0 to the values in Parameter:1,Parameter:2,Parameter:3 (RGB).

    FUNCTION 33 Read Pixel
        GFXGraphicsCommand(33,DCOMMAND);
    DOCUMENTATION
        Read a single pixel at the screen coordinates specified in Parameters:0,1,Parameters:2,3 (X,Y).
        When the routine completes, the result will be in Parameter:0. If sprites are in use, this will be the background only (0..15), if sprites are not in use it may return (0..255)

    FUNCTION 34 Reset Palette
        GFXDefaultPalette();
    DOCUMENTATION
        Reset the palette to the defaults.

    FUNCTION 35 Set Tilemap
        TMPSelectTileMap(cpuMemory+DSPGetInt16(DCOMMAND,4),DSPGetInt16(DCOMMAND,6),DSPGetInt16(DCOMMAND,8));
    DOCUMENTATION
        Set the current tilemap.
        Parameters:0,1 is the memory address of the tilemap, and Parameters:2,3,Parameters:4,5 (X,Y) specifies the offset into the tilemap, in units of pixels, of the top-left pixel of the tile.

    FUNCTION 36 Read Sprite Pixel
        GFXGraphicsCommand(36,DCOMMAND);
    DOCUMENTATION
        Read Pixel from the sprite layer at the screen coordinates specified in Parameters:0,1,Parameters:2,3 (X,Y).
        When the routine completes, the result will be in Parameter:0.
        Refer to Section "Pixel Colors" for details.

    FUNCTION 37 Frame Count
        *((uint32_t *)DPARAMS) = RNDGetFrameCount();
    DOCUMENTATION
        Deposit into Parameters:0..3, the number of v-blanks (full screen redraws) which have occurred since power-on. This is updated at the start of each v-blank period.

    FUNCTION 38 Get Palette
        GFXGetPalette(DPARAMS[0],&DPARAMS[1],&DPARAMS[2],&DPARAMS[3]);
    DOCUMENTATION
        Get the palette colour at the index spcified in Parameter:0. Values are returned in Parameter:1,Parameter:2,Parameter:3 (RGB).

    FUNCTION 39 Write Pixel
        GFXSetDrawColour(DPARAMS[4]);GFXGraphicsCommand(5,DCOMMAND);
    DOCUMENTATION
        Write Pixel index Parameter:4 to the screen coordinate specified in Parameters:0,1,Parameters:2,3 (X,Y).

    FUNCTION 64 Set Color
        GFXSetDrawColour(DPARAMS[0]);
    DOCUMENTATION
        Set Color
        Sets the current drawing colour to Parameter:0

    FUNCTION 65 Set Solid Flag
        GFXSetSolidFlag(DPARAMS[0]);
    DOCUMENTATION
        Set Solid Flag

        Sets the solid flag to Parameter:0, which indicates either solid fill (for shapes) or solid background (for images and fonts)

    FUNCTION 66 Set Draw Size
        GFXSetDrawSize(DPARAMS[0]);
    DOCUMENTATION
        Set Draw Size

        Sets the drawing scale for images and fonts to Parameter:0

    FUNCTION 67 Set Flip Bits
        GFXSetFlipBits(DPARAMS[0]);
    DOCUMENTATION
        Set Flip Bits
        Sets the flip bits for drawing images. Bit 0 set causes a horizontal flip, bit 1 set causes a vertical flip.

    FUNCTION 68 Set Retro Screen
        *DERROR = RSCSetRegisters(DSPGetInt16(DCOMMAND,4));
    DOCUMENTATION
        Shows a character or bitmap screen kept in 6502 memory, as on the Commodore PET or the C64 (VIC-II).
        Parameters:0,1 are the address of a 14 byte register block, or 0 to stop. Once a frame, if anything
        changed, the screen is drawn into display lines 20..219 as 40 x 25 cells of 8 x 8 pixels.

        Register block: +0 mode (0 off, 1 PET text, 2 C64 text, 3 C64 multicolour text, 4 C64 extended
        background colour text, 5 C64 bitmap, 6 C64 multicolour bitmap); +1,2 screen memory (1000 bytes);
        +3,4 character set (PET 128 x 8 bytes, codes 128..255 inverted; C64 256 x 8) or bitmap (8000 bytes);
        +5,6 colour memory (1000 bytes, C64 modes); +7 border colour; +8..11 background colours 0..3
        (PET: +8 paper, +9 ink); +12 console flags: bit 0 sends the console to the screen in text modes
        (screen codes in screen memory, its own 40 x 25 cursor, scrolling in 6502 memory, like the PET and C64
        screen editors), bit 1 says the character set has lower case at 1..26 and capitals at 65..90;
        +13 console text colour (C64 modes). The registers are read every frame. Colours 0..15 are palette entries,
        written to the low 4 bits of each pixel so sprites stay visible.

        Three more modes are built by the video core line by line as the picture is sent, so nothing is drawn
        into the 320 x 240 display while one of them is on; the console's screen comes back when the mode ends.

        Mode 7, 80 x 60 text at 640 x 480, from 6502 memory. Register block of 18 bytes: +0 mode 7; +1,2 screen
        memory (character codes, a row every "stride" bytes); +3,4 character set, 256 x 8 bytes, bit 7 the left
        pixel, or 0 for the firmware's; +5,6 colour memory, a byte per cell, ink in the low and paper in the high
        nibble, palette entries 0..15; +12 console flags (bit 0: the console writes to this screen), +13 the
        colour byte it writes; +14 fine vertical scroll, 0..7; +15 stride (0 = 80); +16,17 interrupt line,
        0..479, or $FFFF for the vertical blank. Screen, colour and stride are read for each row shortly before
        it is shown, so a program interrupted at a line can change them for the rows below.

        Mode 8 (640 x 480: two windows of 80-column text from any memory, with objects over them) and mode 9
        (320 x 240, 256 colours: up to four scrolling tile layers, up to 128 objects, a copper list, a raster
        interrupt) share one register block of 96 bytes: +0 mode, +1 FLIP (write 1 when a frame's changes are
        complete; it is cleared when they are shown), +2 status, +3 lines that left objects out, +5 frame
        counter, +6,7 interrupt line, +8,9 object table (16 bytes an object), +10 objects used, +11 background
        colour, +12,13 copper list, +14..16 palette (far address, bank $FF the firmware's), +19,20 line where
        mode 8's second window starts, +32 on four layers of 16 bytes. Maps, tiles and glyphs are named by far
        addresses (low, high, bank: 0 6502 memory, 1 graphics RAM, 2 and 3 the display memory). Every line has
        a fixed time: what does not fit is left out on that line and reported in the status. The full
        description, with the cost of each thing and a reference renderer in C, is documents/layer-modes in
        the firmware's source.

    FUNCTION 69 Update Retro Screen
        RSCUpdate(DPARAMS[0] != 0);
    DOCUMENTATION
        Draws the retro screen now if anything changed, or always if Parameter:0 is non-zero, instead of
        waiting for the next frame.

