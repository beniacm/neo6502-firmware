// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      dispatch.cpp
//      Authors :   Paul Robson (paul@robsons.org.uk)
//      Date :      22nd November 2023
//      Reviewed :  No
//      Purpose :   Message dispatcher
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include "data/prompt.h"
#include "interface/kbdcodes.h"
#include "interface/filesystem.h"

#define DCOMMAND    (cBlock+0)
#define DFUNCTION   (cBlock+1)
#define DERROR      (cBlock+2)
#define DSTATUS     (cBlock+3)
#define DPARAMS     (cBlock+4)

#define float_abs(n) (((n) < 0.0) ? -(n):(n))

#ifdef PICO
#define TIMECRITICAL(x) __time_critical_func(x)
#else
#define TIMECRITICAL(x) x
#endif

#include "data/neowho.h"

// ***************************************************************************************
//
//							Handle commands sent by message
//
// ***************************************************************************************

void DSPHandler(uint8_t *cBlock, uint8_t *memory)  								// (in flash: 4.5 KB of RAM for the display)
{
	float f1,f2;
	int i1,i2,r;
	uint32_t u1;
	uint8_t u2,u4,cmd;
	char *s;
	uint16_t u3;
	SOUND_UPDATE su;
	bool b1;
	if (*DCOMMAND == 0) {  														// Writing 0 to the control port
		IRQAcknowledge();  														// acknowledges a frame interrupt.
		return;
	}
	*DERROR = 0;                                                                // Clear error state.
	cmd = *DCOMMAND; 															// Get the command.
	*DCOMMAND = 0;					     										// Clear the message indicating completion.
																				// Sweet 16 needs this to call routines. Doesn't matter because
																				// it isn't actually synchronous.
	uint8_t fn = *DFUNCTION;
	RESCUECommand(cmd,fn,false,0);  											// (the start is watched until the
	#include "data/dispatch_code.h"  											// program runs: rescue.cpp)
	RESCUECommand(cmd,fn,true,*DERROR);
}

// ***************************************************************************************
//
//     	  Polling code. Called at low repeat rate. About every 64k cycles is right.
//
// ***************************************************************************************

void TIMECRITICAL(DSPSync)(void) 
{
	KBDSync();
	RSCSync();  														// Retro screen, once a frame
}

// ***************************************************************************************
//
//     	  		Reset interfaces. Called at start, and also on command 0,0
//
// ***************************************************************************************

void DSPReset(void) {
	const char bootString[] = PROMPT;
	MEMInitialiseMemory();RESCUEMark(RS_MEMORY);                                                      // Set up memory, load kernel ROM
	MSEInitialise();  															// Mouse first, before starting graphics.
	CURInitialise();
	RSCReset();  														// No retro screen
	RSDReset();  														// or retro sound,
	IRQSetFrameInterrupt(false);  										// or frame interrupt
	GFXSetMode(0);                                                              // Initialise graphics
	SPRReset();                                                                 // Reset sprites.
	LOGDrawLogo();                                                              // Draw logo
	CONWrite(0x80+3);                                                           // Yellow text
	for (int i = 0;i < 19;i++) CONWrite(19); 
	const char *c = bootString;
#ifdef PICO
	while (*c != '\0' && *c != '\r') CONWrite(*c++);							// The build after the version:
	{	uint8_t p[8];																// store size, switches (API 1,14)
		BLDInformation(0,p);
		CONWriteString(" %luk/%02x%02x",(unsigned long)((p[0] | (p[1] << 8) | (p[2] << 16)) / 1024),p[5],p[4]);
	}
#endif
	while (*c != '\0') CONWrite(*c++);	
	
	RESCUEReport();RESCUEMark(RS_BOOTLINE);
	KBDInitialise();                                                            // Initialise keyboard & USB system.
	KBDEvent(0,0xFF,0);                                                         // Reset the keyboard manager
	SNDInitialise();                                                            // Initialise sound hardware
	SNDManager();                                                               // Initialise sound manager
	SNDResetAll();  													// A song or a note left from before the reset
	CONWrite(0x80+6);
	STOSynchronise();RESCUEMark(RS_STORE_DONE);                                                           // Synchronise storage
	CONWrite(0x80+2);
	IOInitialise(); 															// UEXT Initialise.
}

// ***************************************************************************************
//
//                              Access helper functions
//
// ***************************************************************************************

static char szBuffer[81];  

//
//		Limit a block of size bytes at address so it does not go past the end of the 6502's 64k.
//
uint16_t DSPClampSize(uint32_t address,uint32_t size) {
	uint32_t available = (address < 0x10000) ? 0x10000 - address : 0;
	return (uint16_t)(size < available ? size : available);
}

char *DSPGetString(uint8_t *command,uint8_t paramOffset) {
	uint16_t addr = command[paramOffset]+(command[paramOffset+1]<<8);
	uint8_t *mem = cpuMemory+addr;  											// From here.
	uint8_t length = *mem < sizeof(szBuffer)-1 ? *mem : sizeof(szBuffer)-1;  	// Length to copy.
	length = DSPClampSize(addr+1,length);  										// Not past end of memory.
	memcpy(szBuffer,mem+1,length);                                              // Make ASCIIZ string
	szBuffer[length] = '\0';
	return szBuffer;
}

//
//		File names: a length-prefixed string in 6502 memory made ASCIIZ, in one of two
//		buffers used in turn (a call takes two names at most: rename, copy). A name lasts
//		for the call that took it; between calls the firmware's string to number (strtod.c,
//		a maths call) works in the same RAM.
//
extern "C" { uint32_t dspNameStore[2 * DSP_NAME_SIZE / 4]; }
#define nameBuffer ((char (*)[DSP_NAME_SIZE])dspNameStore)
static int nameNext = 0;

uint8_t *DSPNameArea(void) {  													// Both, as one area of 2 x DSP_NAME_SIZE
	return (uint8_t *)nameBuffer;  												// (for a file copy, once the names are
}  																				// no longer needed)

char *DSPNameBuffer(void) {
	nameNext ^= 1;
	return nameBuffer[nameNext];
}

const char *DSPGetName(uint8_t *command,uint8_t paramOffset) {
	uint16_t addr = command[paramOffset]+(command[paramOffset+1]<<8);
	uint8_t *mem = cpuMemory+addr;  											// From here.
	uint16_t length = DSPClampSize(addr+1,*mem);  								// (at most 255)
	char *name = DSPNameBuffer();
	memcpy(name,mem+1,length);
	name[length] = '\0';
	return name;
}

void DSPSetName(uint8_t *command, uint8_t paramOffset, const char *value) {
	uint16_t addr = command[paramOffset]+(command[paramOffset+1]<<8);
	uint8_t *mem = cpuMemory+addr;  											// From here.
	*mem = std::min((size_t)*mem, std::min(strlen(value), (size_t)DSPClampSize(addr+1,255)));
	memcpy(mem+1, value, *mem);
}

uint16_t DSPGetInt16(uint8_t *command,uint8_t paramOffset) {
	return command[paramOffset] + (command[paramOffset+1] << 8);
}

uint32_t DSPGetInt32(uint8_t *command,uint8_t paramOffset) {
    return DSPGetInt16(command, paramOffset) | (DSPGetInt16(command, paramOffset+2) << 16);
}

void DSPSetInt16(uint8_t *command,uint8_t paramOffset,uint16_t value) {
    command[paramOffset] = value;
    command[paramOffset+1] = value >> 8;
}

void DSPSetInt32(uint8_t *command,uint8_t paramOffset,uint32_t value) {
    DSPSetInt16(command, paramOffset, value);
    DSPSetInt16(command, paramOffset+2, value >> 16);
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//		12-02-24 	Increased buffer size to screen size and truncated to avoid buffer overflow.
//		30-11-26 	Strings are clipped at the end of 6502 memory.
//
// ***************************************************************************************
