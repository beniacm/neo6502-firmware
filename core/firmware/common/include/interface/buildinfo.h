// ***************************************************************************************
//
//      Name :      buildinfo.h
//      Purpose :   What a program can learn about this build (API 1,14)
//
// ***************************************************************************************

#ifndef _BUILDINFO_H
#define _BUILDINFO_H

bool BLDInformation(uint8_t which,uint8_t *params);                             // False: no such part
bool BLDStartSwitches(uint8_t *params);                                         // API 1,15 (false: none)
void BLDPaintStack(int core);                                                   // (firmware: at start)

#endif
