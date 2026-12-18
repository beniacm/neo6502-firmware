// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      flashstore.cpp
//      Purpose :   The part of the flash chip the firmware does not use, for programs
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"
#include "system/dvi_video.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"

#define STORE_OFFSET    (PICO_FLASH_SIZE_BYTES - FLASH_STORE_SIZE)

extern "C" char __flash_binary_end;

//
//      The store as memory, read only, or NULL if this firmware reaches into it.
//
const uint8_t *FLSStore(void) {
    if ((uint32_t)&__flash_binary_end > XIP_BASE + STORE_OFFSET) return NULL;
    return (const uint8_t *)(XIP_BASE + STORE_OFFSET);
}

//
//      Write a 4 KB block. No code can run from flash meanwhile (about 50 ms): core 1
//      sends black lines from a loop in RAM, this core has its interrupts off. If
//      anything gets stuck the watchdog restarts the board after 3 seconds.
//
bool FLSWriteBlock(uint32_t offset,const uint8_t *data) {
    const uint8_t *store = FLSStore();
    if (store == NULL || offset % FLASH_STORE_BLOCK != 0 || offset >= FLASH_STORE_SIZE) return false;
    if (memcmp(store + offset,data,FLASH_STORE_BLOCK) == 0) return true;        // As it is: spare the chip
    watchdog_enable(3000,true);
    DVIHold(true);
    uint32_t irq = save_and_disable_interrupts();
    flash_range_erase(STORE_OFFSET + offset,FLASH_STORE_BLOCK);
    flash_range_program(STORE_OFFSET + offset,data,FLASH_STORE_BLOCK);
    restore_interrupts(irq);
    DVIHold(false);
    hw_clear_bits(&watchdog_hw->ctrl,WATCHDOG_CTRL_ENABLE_BITS);
    return memcmp(store + offset,data,FLASH_STORE_BLOCK) == 0;
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//
// ***************************************************************************************
