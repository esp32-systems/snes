// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      spc700_module.h
//      Purpose :   SPC700, the sound's processor, with its timers, ports and memory
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#pragma once

#include "common_module.h"

typedef struct {
    uint8_t a,x,y,sp,psw;
    uint16_t pc;
    bool stopped;                                                                   // SLEEP or STOP : there is nothing to wake it
    int left;                                                                       // Its cycles left to run, 1.024MHz
    int64_t now;                                                                    // and its time, when there are none
} SPCSTATE;

extern SPCSTATE spc;
extern uint8_t *spcMemory;                                                          // Its 64K. The sound chip uses it too

bool SPCInitialise(void);                                                           // false if there isn't enough memory
void SPCReset(void);
void SPCRunTo(int64_t time);                                                        // In its cycles, ever
uint8_t SPCPortRead(int n);                                                         // As the main processor does. Run it to now first
void SPCPortWrite(int n,uint8_t data);
uint8_t SPCPeek(uint16_t address);                                                  // With no effects
void SPCStep(void);                                                                 // One instruction
//
//      For the debugger : it stops before an address (not -1), or after some instructions (not 0). Then it is held until
//      spcHeld is cleared, and has its time to catch up on. The first after that is done, whatever its address.
//
extern int spcBreaks[2],spcSteps;
extern bool spcHeld;
int SPCDisassemble(uint16_t address,uint8_t (*read)(uint32_t),char *buffer);        // Its length
//
//      The machine has these : the sound chip, at a time.
//
uint8_t SPCReadDSP(uint8_t reg,int64_t time);
void SPCWriteDSP(uint8_t reg,uint8_t data,int64_t time);

#define SPC_N               (0x80)
#define SPC_V               (0x40)
#define SPC_P               (0x20)                                                  // The direct page is page 1
#define SPC_B               (0x10)
#define SPC_H               (0x08)
#define SPC_I               (0x04)
#define SPC_Z               (0x02)
#define SPC_C               (0x01)
