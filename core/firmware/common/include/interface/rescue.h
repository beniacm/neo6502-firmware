// ***************************************************************************************
//
//      rescue.h: marks of how far the start got, for NEO_RESCUE (sources/hardware/rescue.cpp).
//      Without it (and in the emulator) they are nothing.
//
// ***************************************************************************************

#ifndef _RESCUE_H
#define _RESCUE_H

#if defined(NEO_RESCUE) && NEO_RESCUE
#ifdef __cplusplus
extern "C" {
#endif
void RESCUEMark(int n);
void RESCUEPoll(void);
void RESCUEReport(void);
#ifdef __cplusplus
}
#endif
#else
static inline void RESCUEMark(int n) { (void)n; }
static inline void RESCUEPoll(void) {}
static inline void RESCUEReport(void) {}
#endif

#endif
