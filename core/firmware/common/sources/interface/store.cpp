// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      store.cpp
//      Purpose :   The unified store: copy 6502 memory to and from it, swap a block of
//                  each, and say which part of it is free.
//
// ***************************************************************************************
// ***************************************************************************************
//
//      The store is the 128k block that holds the video RAM (0..76799) and the graphics
//      objects (76800..109567); 109568..131071 is reached only through these functions.
//      The 6502 is held while a function runs: it sees the new memory from the first
//      bus cycle after its write to the control port, the fetch of the instruction
//      after that write.
//
// ***************************************************************************************

#include "common.h"

static_assert(STORE_SIZE >= STORE_FREE_START && STORE_SIZE % 4 == 0,"the store holds the video RAM and graphics objects");

#define CONTROL_BLOCK_SIZE  (12)                                                // Command, function, error, status,
                                                                                // parameters 0..7

//
//      Does [address,address+size) meet the control block? It is written after the
//      transfer (the error byte), so it may not take part in one.
//
static bool _STRMeetsControlBlock(uint32_t address,uint32_t size) {
    uint32_t cb = controlPort;
    return address < cb + CONTROL_BLOCK_SIZE && cb < address + size;
}

// ***************************************************************************************
//
//      Copy size bytes between 6502 memory at cpuAddress and the store at storeAddress.
//      Returns 0, or 1 if any byte of either range is outside its memory or the 6502
//      range meets the control block: then nothing has changed.
//
// ***************************************************************************************

uint8_t STRTransfer(int op,uint16_t cpuAddress,uint32_t storeAddress,uint32_t size) {
    if (op < STORE_WRITE || op > STORE_SWAP) return 1;
    if ((uint32_t)cpuAddress + size > MEMORY_SIZE) return 1;                    // No wrap at $FFFF
    if (storeAddress > STORE_SIZE || storeAddress + size > STORE_SIZE) return 1;
    if (size == 0) return 0;
    if (_STRMeetsControlBlock(cpuAddress,size)) return 1;
    uint8_t *cpu = cpuMemory + cpuAddress;
    uint8_t *store = graphicsMemory + storeAddress;
    switch(op) {
        case STORE_WRITE:
            memcpy(store,cpu,size);
            break;
        case STORE_READ:
            memcpy(cpu,store,size);
            break;
        case STORE_SWAP: {                                                      // In pieces, through a buffer
            uint32_t buffer[128];                                               // (memcpy copies words where
            while (size != 0) {                                                 // it can)
                uint32_t n = (size < sizeof(buffer)) ? size : sizeof(buffer);
                memcpy(buffer,cpu,n);
                memcpy(cpu,store,n);
                memcpy(store,buffer,n);
                cpu += n;store += n;size -= n;
            }
            break;
        }
    }
    return 0;
}

// ***************************************************************************************
//
//      A range of the store, [start,end):
//          0   all of it
//          1   free now: after the graphics objects the loaded .gfx graphics use (what
//              their header says; sprites and tiles read nothing past that)
//          2   free always: the part that only these functions reach
//          3   the video RAM the display does not use in the mode it is in now, from 0
//              (the 320 x 240 screen: none; mode 7: below its table; mode 8: below its
//              tables; mode 9: all). What a program keeps there itself is not counted.
//      Returns 1 for any other number.
//
// ***************************************************************************************

static uint32_t _STRGraphicsUsed(void) {
    const uint8_t *h = gfxObjectMemory;
    if (h[0] == 0) return 0;                                                    // None loaded
    uint32_t used = 256 + (h[1] + h[2]) * (16*16/2) + h[3] * (32*32/2);
    used = (used + 3) & ~3u;                                                    // (word aligned)
    return (used < GFX_MEMORY_SIZE) ? used : GFX_MEMORY_SIZE;
}

uint8_t STRRange(uint8_t which,uint32_t *start,uint32_t *end) {
    *end = STORE_SIZE;
    switch(which) {
        case 0:
            *start = 0;
            break;
        case 1:
            *start = GFX_MEMORY_OFFSET + _STRGraphicsUsed();
            break;
        case 2:
            *start = STORE_FREE_START;
            break;
        case 3:
            *start = 0;
            if (RSCHiresRegisters() != 0) {
                *end = VIDEO_MEMORY_SIZE - 16384;                               // Mode 7's colour table
            } else if (RSCLayerRegisters() != 0) {
                *end = (cpuMemory[RSCLayerRegisters()] == 8) ?
                            VIDEO_MEMORY_SIZE - 36864 : VIDEO_MEMORY_SIZE;      // Mode 8's fonts and tables
            } else {
                *end = 0;                                                       // The 320 x 240 screen
            }
            break;
        default:
            *start = *end = 0;
            return 1;
    }
    return 0;
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//      22-12-26    First version
//
// ***************************************************************************************
