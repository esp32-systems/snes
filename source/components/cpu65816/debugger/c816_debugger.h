// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      c816_debugger.h
//      Purpose :   CPU debugger, on the board and in the runtime.
//      Date :      24th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Compiled when CPU_DEBUGGER is defined. The machine calls DBGExecute() to run the CPU, which calls the machine's own
//      function to do it. If there is a breakpoint it runs an instruction at a time, and looks at each, which is slower. Scroll Lock
//      stops it and shows the debugger's screen ; the runtime's -debug option starts it stopped.
//
//      The screen is drawn in the middle of the display's frame buffer, over what is there,
//      which is put back when it goes. While it shows, the machine should not draw
//      (DBGIsShowing()).
//

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "cpu65816.h"

typedef void (*DBGINFOFUNCTION)(int line,char *buffer);                             // "NAME\tVALUE\tNAME\tVALUE", 0-6

typedef void (*DBGRUNFUNCTION)(C816STATE *c);
void DBGSetMachine(uint8_t (*peek)(uint32_t address),DBGINFOFUNCTION info,void (*reset)(void),int64_t (*clock)(void));
void DBGSetCPU(DBGRUNFUNCTION execute,DBGRUNFUNCTION step);                         // Until left is 0 or less, and one instruction
//
//      Memories that the CPU can't see, for F3. And the other processor, the SPC700, for F10 : sync brings it to the CPU's time.
//
typedef struct { const char *name;uint8_t (*read)(uint32_t address);uint32_t size; } DBGMEMORY; // Name : up to 7 letters
void DBGSetMemories(const DBGMEMORY *memories,int count);
void DBGSetSound(void (*sync)(void));
void DBGNewFrame(void);                                                             // A frame begins : CY is counted from here
void DBGSetIdle(void (*function)(void));                                            // Called all the time while stopped
void DBGStartStopped(void);                                                         // Start in the debugger (-debug)
void DBGExecute(C816STATE *c);                                                      // Run it until its time is gone, under the debugger
bool DBGIsShowing(void);                                                            // The debugger's screen is on the display.
void DBGKeyPressed(uint8_t code);                                                   // For every key, as it goes down, that isn't the menu's
bool DBGIsStopped(void);
int DBGStepOverAddress(uint32_t address);                                           // After a JSR or JSL there, else -1.
void DBGAfterReset(void);                                                           // Call it when the CPU has been reset.
