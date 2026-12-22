// ***************************************************************************************
// ***************************************************************************************
//
//		Name : 		memory.h
//		Author :	Paul Robson (paul@robsons.org.uk)
//		Date : 		20th November 2023
//		Reviewed :	No
//		Purpose :	Setup for Memory
//
// ***************************************************************************************
// ***************************************************************************************

#ifndef _MEMORY_h
#define _MEMORY_h

#define MEMORY_SIZE  0x10000 	// 64k
#define GFX_MEMORY_SIZE 0x8000  // 32k for sprites/tiles/etc.

//
//		The unified store: one block of 128k holding the video RAM (76800 bytes, blitter pages
//		$80/$81), then the graphics objects (32k, page $90), then 21504 bytes that only the store
//		functions (group 12, 7..10) reach. Its name is graphicsMemory, as the video RAM starts it;
//		gfxObjectMemory is a part of it. A store address is an offset in it (0..$1FFFF).
//
#define VIDEO_MEMORY_SIZE 	(320*240) 										// = MAXGRAPHICSMEMORY
#define GFX_MEMORY_OFFSET 	VIDEO_MEMORY_SIZE  								// Where the graphics objects start
#ifndef STORE_SIZE
#define STORE_SIZE 			0x20000  										// The whole block (a build may set
#endif  																		// less: the RP2040 is short of RAM)
#define STORE_FREE_START 	(GFX_MEMORY_OFFSET + GFX_MEMORY_SIZE) 			// Reached by nothing else

#define DEFAULT_PORT 0xFF00

extern uint8_t  cpuMemory[];
extern uint8_t graphicsMemory[];   												// The unified store (STORE_SIZE)
#define gfxObjectMemory (graphicsMemory + GFX_MEMORY_OFFSET)  					// (4 byte aligned)
extern uint16_t consoleMemory[];

extern uint16_t controlPort;
//
//		Access the control port address via this Macro !
//
#define CONTROLPORT 	(controlPort)

void MEMInitialiseMemory(void);
void MEMLoadBasic(void);

#define STORE_WRITE 	0  														// 6502 memory to the store
#define STORE_READ 		1  														// the store to 6502 memory
#define STORE_SWAP 		2  														// exchange them
uint8_t STRTransfer(int op,uint16_t cpuAddress,uint32_t storeAddress,uint32_t size);
uint8_t STRRange(uint8_t which,uint32_t *start,uint32_t *end);

#endif

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//
// ***************************************************************************************
