// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      cpu65816.h
//      Purpose :   WDC 65C816 processor : its state, and the calls into it.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#pragma once

#include <stdint.h>
#include <stdbool.h>

//
//      The memory as the processor sees it is pages of 8K. base + the whole 24 bit address is where a byte is, and 0 means that
//      it isn't only memory, so a function is asked. The cost is how long each byte takes. There are 8 more at the end, the
//      same as the first 8, as an indexed address can go past the end.
//
#define C816_PAGE_BITS      (13)
#define C816_PAGES          (2048 + 8)

typedef struct { uintptr_t base;int32_t cost; } C816PAGE;

typedef struct {
    uint16_t a,x,y;                                                                 // A is all 16 bits (B:A)
    uint16_t s,d;                                                                   // Stack, direct page
    uint8_t dbr,pbr;                                                                // Data, program banks
    uint16_t pc;
    uint8_t p;                                                                      // N V M X D I Z C (M, X 1 in emulation)
    bool e;                                                                         // Emulation mode
    bool waiting;                                                                   // WAI : until an interrupt line
    bool stopped;                                                                   // STP : until a reset
    bool nmi;                                                                       // An NMI is to be taken
    uint8_t irq;                                                                    // What is asking for an interrupt : a bit for each
    uint8_t bus;                                                                    // What was last on the data bus,
    const uint8_t *at;                                                              // if this is NULL, or else the instruction
    bool halt;                                                                      // Go no further : something else has the bus (DMA)
    bool wasHalted;                                                                 // and it has just gone on
    int left;                                                                       // The time left to run
    int kept;                                                                       // and time put by, to have the processor stop and look
    int apart;                                                                      // and what is left while there is only a step
} C816STATE;

#define C816_P_N            (0x80)                                                  // Status register bits.
#define C816_P_V            (0x40)
#define C816_P_M            (0x20)                                                  // Accumulator 8 bit (emulation : 1)
#define C816_P_X            (0x10)                                                  // Index 8 bit (emulation : B, pushed)
#define C816_P_D            (0x08)
#define C816_P_I            (0x04)
#define C816_P_Z            (0x02)
#define C816_P_C            (0x01)

//
//      In a function that memory calls : look at the interrupts, and anything else, after this instruction.
//
static inline void C816Look(C816STATE *c) { c->kept += c->left;c->left = 0; }
static inline void C816LookNext(C816STATE *c) { c->kept += c->left - 1;c->left = 1; } // After the instruction after this

void C816ResetState(C816STATE *c,uint16_t pc);
int C816Disassemble(uint32_t address,int *flags,uint8_t (*read)(uint32_t),char *buffer);
