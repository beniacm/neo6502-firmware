// ***************************************************************************************
//
//      Forced into PicoDVI's dvi.c (see sources/CMakeLists.txt): the vertical repeat
//      becomes a variable, so that 320x240 (each line twice) and 640x480 (each line
//      once) can be switched while running. dvi.c uses it only in its DMA IRQ.
//
// ***************************************************************************************

#pragma once
#ifdef __cplusplus
extern "C" {
#endif
extern volatile unsigned int dvi_vertical_repeat;
#ifdef __cplusplus
}
#endif
// It is 1 or 2. Written like this the compiler tests a bit where dvi.c has "line % repeat":
// with the plain variable that is a division, on every line, in the interrupt.
#define DVI_VERTICAL_REPEAT (dvi_vertical_repeat == 1 ? 1u : 2u)
