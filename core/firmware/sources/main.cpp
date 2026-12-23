// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      main.cpp
//      Author :    Paul Robson (paul@robsons.org.uk)
//      Date :      20th November 2023
//      Reviewed :  No
//      Purpose :   Main program.
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include "system/processor.h"
#include "system/tick.h"
#include "hardware/watchdog.h"

// ***************************************************************************************
//
//                                  Reset the RP2040
//
// ***************************************************************************************

void ResetSystem(void) {
    CONWriteString("Resetting.\n");
#if NEO_RESET_CLOSE
    if (!(RESCUESwitches() & SW_NOCLOSE)) FISCloseFileHandle(0xFF);             // What is written reaches the disk
#endif
    if (!(RESCUESwitches() & SW_NOSYNC)) STOFlush();                            // and the stick's flash
    watchdog_enable(1,1);                                                       // Enable the watchdog timer
    while (true) {}                                                             // Ignore it.
}

// ***************************************************************************************
//
//                                  Main program
//
// ***************************************************************************************

int main() {
    RESCUEMark(RS_MAIN);                                                        // (NEO_SELFHEAL: how far the start got)
    BLDPaintStack(0);                                                           // For API 1,14's stack depth
    DSPReset();                                                                 // Initialises everything.
    THWStart();
    while (1) CPUExecute();                                                     // Doesn't have to loop but can.
}

// ***************************************************************************************
//
//                                  Dummy debug write
//
// ***************************************************************************************

void FDBWrite(uint8_t c) {
    if (SERSetup()) {
        SERWriteByte(c);
    }
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//
// ***************************************************************************************

