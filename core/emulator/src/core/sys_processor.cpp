// *******************************************************************************************************************************
// *******************************************************************************************************************************
//
//		Name:		sys_processor.c
//		Purpose:	Processor Emulation.
//		Created:	22nd November 2023
//		Author:		Paul Robson (paul@robsons.org.uk)
//
// *******************************************************************************************************************************
// *******************************************************************************************************************************

#include "layer_ref.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <cstdint>
#include "sys_processor.h"
#include "sys_debug_system.h"
#include "hardware.h"
#include "common.h"

// *******************************************************************************************************************************
//
//														CPU / Memory
//
// *******************************************************************************************************************************

LONG32 cycles;																		// Cycle Count.
static uint32_t cyclesBefore = 0;

uint32_t CPUGetCycleCount(void) {  													// 6502 cycles run
	return cyclesBefore + cycles;
}
static int argumentCount;
static char **argumentList;
static bool useDebuggerKeys = false;  												// Use the debugger keys.
static bool traceMode = false;														// Dump each CPU instruction to stdout.
static bool exitOnReset = false; 													// System reset (API 1,7) exits the emulator.

WORD16 CPUGetPC(void) {
	return CPUGetPC65();
}

// *******************************************************************************************************************************
//
//											   	Read and Write Functions
//
// *******************************************************************************************************************************

BYTE8 *CPUAccessMemory(void) {
	return cpuMemory;
}

BYTE8 Read(WORD16 address) {
	return cpuMemory[address];
}

void _Write(WORD16 address,BYTE8 data) { 
	 cpuMemory[address] = data;			
	 if (address == CONTROLPORT) {
	 	DSPHandler(cpuMemory+address,cpuMemory);
	 }
}

// *******************************************************************************************************************************
//
//													Remember Arguments
//
// *******************************************************************************************************************************

void CPUSaveArguments(int argc,char *argv[]) {
	argumentCount = argc;
	argumentList = argv;
}

// *******************************************************************************************************************************
//
//														Read Neo File
//
// *******************************************************************************************************************************

static FILE *fInputFile = NULL;

static uint8_t CPUReadByte(uint8_t *p) {
	return fgetc(fInputFile);
}

void CPUReadNeoFile(char *fileName) {
	uint8_t header[8];
	printf("Trying to read header for %s\n",fileName);	
	fInputFile = fopen(fileName,"rb"); 												// Open file.
	if (fInputFile == NULL) return;

	for (int i = 0;i < 8;i++) header[i] = CPUReadByte(NULL);  
	bool isExec = header[0] == 0x03 && header[1] == 0x4E &&  						// Look for the magic number
								header[2] == 0x45 && header[3] == 0x4F;
	printf("Header check %d\n",(int)isExec);
	if (!isExec) { fclose(fInputFile);return; }
	printf("Header found.\n");
	uint16_t execAddress = header[6] + (header[7] << 8); 							// Get the execute address
	printf("Execute from $%x\n",execAddress);
	bool processing = true; 
	int error = 0;
	while (processing && error == 0) {
		error = FIOReadBlock(CPUReadByte,NULL,&processing); 						// Read one block.
	}
	fclose(fInputFile);
	if (execAddress != 0xFFFF) {  													// Not the default $FFFF e.g. don't execute
		cpuMemory[0xFFFC] = execAddress & 0xFF;
		cpuMemory[0xFFFD] = execAddress >> 8;
	}
}

// *******************************************************************************************************************************
//
//														Reset the CPU
//
// *******************************************************************************************************************************

//#include "binary.h"

void CPUReset(void) {
	char command[128];

	for (int i = 1;i < argumentCount;i++) { 										// Look for loads.
		strcpy(command,argumentList[i]);  											// Copy command
		printf("[%s]\n",command);
		char *pos = strchr(command,'@'); 											// Look for splitting @
		if (pos != NULL) {
			int ch,address;
			unsigned char *p;
			*pos++ = '\0'; 															// Split it
			if (strcmp(pos,"page") == 0) { 											// Load to page.
				address = cpuMemory[0x820] + (cpuMemory[0x821] << 8);
			} else {
				if (sscanf(pos,"%x",&address) != 1)  								// Hex -> Decimal
							exit(fprintf(stderr,"Bad format %s",pos));
			}
			if (strcmp(command,"run") == 0) {  										// Arbitrary run address run@x
				printf("Run machine code from $%x\n",address);
				cpuMemory[0xFFFC] = address & 0xFF;  								// 6502 run.
				cpuMemory[0xFFFD] = address >> 8;
			} else {
				p = cpuMemory+address;				 								// Load here.	
				if (address == 0xFFFF) p = gfxObjectMemory;  						// Load to graphics memory
				printf("Load %s to %x\n",command,address);
				FILE *f = fopen(command,"rb");  									// Read file in and copy to RAM.
				if (f == NULL) exit(fprintf(stderr,"Bad file %s",command));
				while (ch = fgetc(f),ch >= 0) {
					*p++ = ch;
					address = (address+1) & 0xFFFF;
				}
				fclose(f);
			}
		} else {			
			if (strcmp(command,"cold") == 0) { 										// Cold boots from $800
				printf("Cold boot $800\n");
				cpuMemory[0xFFFC] = 0;cpuMemory[0xFFFD] = 8;
			}
			if (strcmp(command,"warm") == 0) { 										// Warm boots from $803
				printf("Warm boot $803\n");
				cpuMemory[0xFFFC] = 3;cpuMemory[0xFFFD] = 8;
			}
			if (strcmp(command,"exec") == 0) { 										// Warm boots from $806
				printf("Warm boot $806\n");
				cpuMemory[0xFFFC] = 6;cpuMemory[0xFFFD] = 8;
			}
			if (strcmp(command,"keys") == 0) { 										// Keys work properly.
				useDebuggerKeys = true;
			}
			if (strncmp(command,"path:",5) == 0) {  								// Set storage path
				HWSetDefaultPath(command+5);
			}
			if (strncmp(command,"usbserial:",10) == 0) {  							// Host serial port as the
				USBSOpenHostPort(command+10);  										// USB serial adapter.
			}
			if (strcmp(command,"trace") == 0) { 									// Dump every CPU instruction to stdout.
				traceMode = true;
			}
			if (strncmp(command,"record:",7) == 0) {  								// Record video and sound,
				HWStartRecording(command+7);  										// a frame at a time
			}
			if (strcmp(command,"exitonreset") == 0) { 								// Reset exits, so tests can finish.
				exitOnReset = true;
			}
			if (strlen(command) > 4 && 												// Load .NEO file (case-insensitive
						strcasecmp(command+strlen(command)-4,".neo") == 0) {	// so FTD.NEO / Foo.Neo also match).
				CPUReadNeoFile(command);
			}
		}
	}
	HWReset();																		// Reset Hardware
	CPUReset6502();
}

// *******************************************************************************************************************************
//
//							When non-zero disables the debugger keys, requiring control
//
// *******************************************************************************************************************************

int CPUUseDebugKeys(void) {
	return useDebuggerKeys ? 1 : 0;
}

// *******************************************************************************************************************************
//
//					True if a system reset should exit the emulator (headless tests)
//
// *******************************************************************************************************************************

int CPUExitOnReset(void) {
	return exitOnReset ? 1 : 0;
}

// *******************************************************************************************************************************
//
//												Execute a single instruction
//
// *******************************************************************************************************************************

uint8_t hiresFrame[480][640][3];  												// The picture of modes 7 to 9, RGB

static H8State layerState;
static uint16_t beamRegs = 0;  													// The block in use this frame
static bool beamLayers = false;

bool CPUBeamMode(void) {  														// A mode drawn line by line is on
	return RSCHiresRegisters() != 0 || RSCLayerRegisters() != 0;
}

//
//		As the blank starts: what the next frame shows (as core 1 does it).
//
//
//		Mode 8: in each vertical blank the firmware writes the fonts and colour tables of
//		the text windows into the top 36k of the video RAM (lay8.c, _windows): window 0's
//		font at 41984 (2k) and colours at 60416 (16k), window 1's at 39936 and 44032, each
//		only while its window is on, and window 1's not when it shares window 0's font slot
//		or colour base. A program sees that memory overwritten. The emulator draws from its
//		own tables, but writes there in the same way, so a program finds the same memory
//		taken: font slots $A5, colour tables $5A (the firmware's bytes are TMDS symbols).
//
static void _CPUMode8Tables(void) {
	if (layerState.mode != 8) return;
	uint8_t *top = graphicsMemory + 320 * 240;
	const uint8_t *r0 = layerState.r + H8R_LAYER;
	bool on0 = (r0[H8L_TYPE] == H8T_TEXT);
	for (int k = 0;k < 2;k++) {
		const uint8_t *r = layerState.r + H8R_LAYER + H8_LAYERSIZE * k;
		if (r[H8L_TYPE] != H8T_TEXT) continue;
		if (!(k == 1 && on0 && r[H8L_SET] == r0[H8L_SET])) memset(top - 34816 - 2048 * k,0xA5,2048);
		if (!(k == 1 && on0 && r[H8L_BASE] == r0[H8L_BASE])) memset(top - 16384 - 16384 * k,0x5A,16384);
	}
}

//
//		Mode 7 likewise: the firmware builds its colour table in the top 16 KB of the video
//		RAM (60416..76799) every frame; here it is $5A.
//
static void _CPUMode7Table(void) {
	memset(graphicsMemory + 320 * 240 - 16384,0x5A,16384);
}

static void _CPUBeamBlank(void) {
	beamLayers = RSCLayerRegisters() != 0;
	beamRegs = beamLayers ? RSCLayerRegisters() : RSCHiresRegisters();
	if (!beamLayers) {
		layerState.latched = 0;
		if (beamRegs != 0) _CPUMode7Table();
		return;
	}
	if (layerState.font == NULL) h8Init(&layerState,RSCHiresFontByte);
	uint8_t pal[256][3];
	for (int i = 0;i < 256;i++) GFXGetPalette(i,&pal[i][0],&pal[i][1],&pal[i][2]);
	H8Mem mem = { cpuMemory,gfxObjectMemory,graphicsMemory };
	h8FrameStart(&layerState,&mem,beamRegs,pal);
	_CPUMode8Tables();
}

static void _CPUBeamLine(int y) {
	uint8_t (*out)[3] = hiresFrame[y];
	if (beamRegs == 0) { memset(out,0,640*3);return; }
	if (beamLayers) {
		H8Mem mem = { cpuMemory,gfxObjectMemory,graphicsMemory };
		if (layerState.mode == 8) { h8Line(&layerState,&mem,y,out[0],NULL);return; }
		if (y & 1) { memcpy(out,hiresFrame[y-1],640*3);return; }  				// Mode 9: each line twice
		static uint8_t rgb[320][3];
		h8Line(&layerState,&mem,y/2,rgb[0],NULL);
		for (int x = 0;x < 640;x++) memcpy(out[x],rgb[x/2],3);
		return;
	}
	uint8_t pix[640],pal[16][3];
	RSCHiresLine(y,pix);
	for (int i = 0;i < 16;i++) GFXGetPalette(i,&pal[i][0],&pal[i][1],&pal[i][2]);
	for (int x = 0;x < 640;x++) memcpy(out[x],pal[pix[x] & 15],3);
}

BYTE8 CPUExecuteInstruction(void) {
	BYTE8 forceSync = 0;

	if (CPUGetPC() == 0xFFFF) {
		printf("Hit CPU $FFFF - exiting emulator\n");
		CPUExit();
		return FRAME_RATE;
	}

    if (traceMode) {
		char mem[10]; // "XX XX XX \0"
		char dasm[32];
		DBGXDumpMem(CPUGetPC(), DBGXInstructionSize65(CPUGetPC()), mem);
		DBGXDasm65(CPUGetPC(), dasm);
		printf("%04x  %-10s %s\n", CPUGetPC(), mem, dasm);
	}

	forceSync = CPUExecute6502();

	int cycleMax = CYCLES_PER_FRAME; 	
	static int lastLine = -1;  														// Modes 7-9 follow the beam: 525 lines
	if (CPUBeamMode()) {  												// a frame, the first 480 shown
		int line = (int)((int64_t)cycles * 525 / cycleMax);
		while (lastLine < line && lastLine < 524) {
			lastLine++;
			if (lastLine < 480) _CPUBeamLine(lastLine);
			if (lastLine == 480) _CPUBeamBlank();
			int raster = RSCRasterLine();
			if (raster >= 0 && beamLayers && layerState.mode == 9) raster *= 2;  											// Its interrupt, at a line or
			if (lastLine == (raster < 0 ? 480 : raster)) IRQFrameTick();  			// as the blank starts
		}
	}
	if (cycles >= cycleMax || forceSync != 0) lastLine = -1;
	if (cycles < cycleMax && forceSync == 0) return 0;								// Not completed a frame.
	cyclesBefore += cycles;  														// Cycles of earlier frames
	cycles = 0;																		// Reset cycle counter.
	HWSync();																		// Update any hardware
	return FRAME_RATE;																// Return frame rate.
}

// *******************************************************************************************************************************
//
//												Read/Write Memory
//
// *******************************************************************************************************************************

BYTE8 CPUReadMemory(WORD16 address) {
	return Read(address);
}

void CPUWriteMemory(WORD16 address,BYTE8 data) {
	Write(address,data);
}

#include "gfx.h"

// *******************************************************************************************************************************
//
//		Execute chunk of code, to either of two break points or frame-out, return non-zero frame rate on frame, breakpoint 0
//
// *******************************************************************************************************************************

BYTE8 CPUExecute(WORD16 breakPoint1,WORD16 breakPoint2) { 
	BYTE8 next;
	BYTE8 brk = 0x03;
	do {
		BYTE8 r = CPUExecuteInstruction();											// Execute an instruction
		if (r != 0) return r; 														// Frame out.
		next = CPUReadMemory(CPUGetPC());
	} while (CPUGetPC() != breakPoint1 && CPUGetPC() != breakPoint2 && next!=brk);	// Stop on breakpoint or UNOP, which is now break debugger
	return 0; 
}

// *******************************************************************************************************************************
//
//									Return address of breakpoint for step-over, or 0 if N/A
//
// *******************************************************************************************************************************

WORD16 CPUGetStepOverBreakpoint(void) {
	BYTE8 opcode = CPUReadMemory(CPUGetPC());										// Current opcode.
	int offset = CPUGetStep65(opcode); 									 			// Get offset
	if (offset != 0) offset = (CPUGetPC()+offset) & 0xFFFF;							// Step over Subroutines
	return offset;																	// Do a normal single step
}

// *******************************************************************************************************************************make //
//												Called at exit, dumps CPU memory
//
// *******************************************************************************************************************************

void CPUEndRun(void) {
	FILE *f = fopen("memory.dump","wb");
	fwrite(cpuMemory,1,MEMSIZE,f);
	fclose(f);	
}

void CPUExit(void) {	
	printf("Exiting.\n");
	GFXExit();
}



