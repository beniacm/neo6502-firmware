// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      gamepad.h
//      Authors :   Sascha Schneider (schneider.sascha@mein.gmx)
//      Date :      25st March 2024
//      Reviewed :  No
//      Purpose :   Gamepad prototypes
//
// ***************************************************************************************
// ***************************************************************************************

#ifndef _GAMEPAD_H
#define _GAMEPAD_H

uint8_t GMPGetControllerCount(void);
uint32_t GMPReadDigitalController(uint8_t index);

#define GMP_RAW_SIZE    (22)                                                        // bytes GMPReadRawReport gives
void GMPReadRawReport(uint8_t *target);

#endif

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//
// ***************************************************************************************
