// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      processor_pio.cpp
//      Authors :   Sascha Schneider
//                  Oliver Schmidt
//                  Rien Matthijsse
//                  Angel Sancho
//      Date :      8th December 2023
//      Reviewed :  No
//      Purpose :   Drive the 65C02 processor via PIO
//
// ***************************************************************************************
// ***************************************************************************************

#include "common.h"

#define PICO_NEO6502
#define CHIPS_IMPL

#include "system/wdc65C02cpu.h"
#include "sm0_memory_emulation_with_clock.pio.h"

//
//      The frame interrupt drives the 6502's IRQ line (low = interrupt).
//
void __time_critical_func(CPUSetIRQLine)(bool on) {
    gpio_put(_IRQ_PIN, on ? 0 : 1);
}

//
//      6502 cycles executed: every bus cycle passes through the loop below. The
//      count is taken when the 6502 calls the API, the only time it is read.
//
static uint32_t cyclesHigh = 0;
static uint32_t cyclesAtCall = 0;

uint32_t CPUGetCycleCount(void) {
    return cyclesAtCall;
}

void initPio() {
    uint offset = 0;

    offset = pio_add_program(pio1, &memory_emulation_with_clock_program);
    memory_emulation_with_clock_program_init(pio1, 0, offset);
    pio_sm_set_enabled(pio1, 0, true);
}

// ***************************************************************************************
//
//                      Start and run the CPU. Does not have to return.
//
// ***************************************************************************************

void __time_critical_func(CPUExecute)(void) {
    wdc65C02cpu_init();
    initPio();
    wdc65C02cpu_reset();

    union u32
    {
        uint32_t value;
        struct {
            uint16_t address;
            uint8_t flags;
        } data;
    } value;
    
    uint16_t count = 0;
    uint8_t consecutive_writes = 0;
    const uint16_t cp = CONTROLPORT;
    
    while (1) {
        // Ensures synchronization with the PIO during W65C02 interrupts
        if(consecutive_writes < 3) {
            value.value = pio_sm_get(pio1, 0);
        } else {
            consecutive_writes = 0;
            value.value = pio_sm_get_blocking(pio1, 0);
        }
      
        if (value.data.flags & 0x8) { // 65C02 Read
            pio_sm_put(pio1, 0, cpuMemory[value.data.address]);
            
            consecutive_writes = 0;
            
            __asm volatile (
              "nop; nop; nop; nop\n\t"
              "nop; nop; nop; nop\n\t"
              "nop; nop; nop; nop\n\t"
              "nop; nop\n\t"
              ::: "memory"
            );
          
        } else { // 65C02 Write
            consecutive_writes++;
            
            // Safe to do without blocking since the PIO state machine always finishes first
            cpuMemory[value.data.address] = pio_sm_get(pio1, 0);
            
            if ((uint8_t)value.value == 0x00) {
                if (value.data.address == cp) {
                    cyclesAtCall = (cyclesHigh << 16) | count;
                    DSPHandler(cpuMemory + controlPort, cpuMemory);
                }
            }
            
            __asm volatile (
              "nop\n"
              ::: "memory"
            );
        }
        
        if (!count++) {
            cyclesHigh++;
            DSPSync();
        }
    }
}

// ***************************************************************************************
//
//      Date        Revision
//      ====        ========
//		 13-03-26     Optimized main CPU loop and PIO state machine code
//
// ***************************************************************************************
