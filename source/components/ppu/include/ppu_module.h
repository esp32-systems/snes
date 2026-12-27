// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      ppu_module.h
//      Purpose :   The two picture chips, 5C77 and 5C78
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      It is in two halves, as they are on different cores of the board. The ports (ppu_ports.c) are where the processor is. They
//      keep what can be read, and send everything that is written on to the other, as words, with "draw this line" among them. The
//      other half (ppu_draw.c) has its own copy of the memories, and draws.
//

#pragma once

#include "common_module.h"

#define PPU_WIDTH           (256)
#define PPU_ROWS            (239)                                                   // At most. Usually 224

// *******************************************************************************************
//
//                                      The ports
//
// *******************************************************************************************

bool PPUInitialise(void);                                                           // false if there isn't enough memory
void PPUReset(bool isPAL);
void PPUWrite(int reg,uint8_t data);                                                // 0 to 3F, for 2100 to 213F
int PPURead(int reg);                                                               // -1 : nothing. The last data on the bus is what is read
void PPUWriteVideo(uint16_t data);                                                  // 2118 and 2119, one after the other
void PPULatch(int h,int v);                                                         // The counters, for 213C and 213D
void PPUSetTime(int line,bool isBlank);                                             // For what can be written when
void PPUStartFrame(bool field);
void PPUStartBlank(void);                                                           // After the last line
void PPULine(int line,bool draw);                                                   // 1 is the first
int PPURows(void);                                                                  // 224 or 239
bool PPUIsInterlaced(void);
bool PPUIsBlank(void);                                                              // Forced
uint8_t PPUPeek(int reg);                                                           // What was last written to it
uint16_t *PPUVideo(void);                                                           // Its 32K words,
uint16_t *PPUColours(void);                                                         // 256,
uint8_t *PPUObjects(void);                                                          // and 544 bytes, for the debugger and control.py
//
//      The machine has this : give a word to PPUDo(), in order, some time.
//
void PPUSend(uint32_t what);

// *******************************************************************************************
//
//                                      Drawing
//
// *******************************************************************************************

bool PPUTakeMemory(void);                                                           // Before anything else is started
bool PPUDrawInitialise(void);
void PPUDo(uint32_t what);
//
//      What it is sent. The top bit is a word of its memory : the address, and 16 bits.
//
#define PPU_VIDEO(a,d)      (0x80000000 | ((uint32_t)(a) << 16) | (d))
enum { PPU_REGISTER,PPU_COLOUR,PPU_OBJECT,PPU_LINE,PPU_FRAME,PPU_END,PPU_RESET };
#define PPU_SEND(what,a,d)  (((uint32_t)(what) << 28) | ((uint32_t)(a) << 16) | (d))
//
//      The machine has this : a row is ready. 256 or 512 colours of 15 bits, red lowest, and a brightness of 0 to 15.
//
typedef struct { int row,rows,width,brightness;bool interlaced,field; } PPUROW;
void PPUOutput(const PPUROW *r,const uint16_t *colours);
void PPUHide(int layers);                                                           // Bits 0 to 3 the backgrounds, 4 the objects
