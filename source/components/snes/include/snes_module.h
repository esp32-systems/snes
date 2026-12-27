// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_module.h
//      Purpose :   The Super Nintendo : its machine, and what the application uses of it
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#pragma once

#include "common_module.h"
#include "cpu65816.h"

#define MCH_CLOCK_NTSC  (21477273)                                                  // Its master clock
#define MCH_CLOCK_PAL   (21281370)
#define MCH_LINE        (1364)                                                      // Of it in a line
#define MCH_MAX_SPEED   (16)
#define MCH_SOUND_RATE  (32040)                                                     // Samples a second

typedef struct {
    uint64_t cycles,busy;                                                           // The processor's instructions' time (master clocks), and microseconds
    uint32_t frames,drawn;
    int outOfStep;                                                                  // With the display, microseconds. -1 : not kept
} MCHSTATISTICS;

//      snes_memory.c
extern C816STATE c816;
extern C816PAGE mchReads[C816_PAGES],mchWrites[C816_PAGES];
bool MCHTakeMemory(void);                                                           // Before anything else is started : it needs two big pieces
bool MCHInitialise(void);                                                           // false if there isn't enough memory
void MCHReset(void);                                                                // Turn it off, and on
void MCHPressReset(void);                                                           // Its button : the memory stays
void MCHRunFrame(bool draw);
int64_t MCHClock(void);                                                             // Master clocks since it was made
int64_t MCHNow(void);                                                               // The same, inside an instruction
int MCHGetLine(void);
int MCHFrameTime(void);                                                             // Microseconds
bool MCHIsPAL(void);
uint8_t MCHPeek(uint32_t address);                                                  // As the processor sees it, with no effects
void MCHPoke(uint32_t address,uint8_t data);
uint8_t MCHRead(uint32_t address);                                                  // As DMA does
uint8_t *MCHWork(void);                                                             // Its own 128K
void MCHSetCost(uint32_t from,uint32_t to,int cost);
void MCHCartInterrupt(bool on);
void MCHSetTurbo(int on);                                                           // The processor has all the time there is
int MCHGetTurbo(void);
void MCHAdjustTurbo(int taken,int most);                                            // After a frame, microseconds
uint8_t MCHGetRegister(int reg);                                                    // 4200 to 421F, 4300 to 437F : for the debugger
//      snes_run.c
bool MCHUpdate(void);                                                               // Run a frame, if it is time for one
void MCHSetSpeed(int times);                                                        // 0 is flat out
int MCHGetSpeed(void);
void MCHPause(bool on);
bool MCHIsPaused(void);
void MCHRunFrames(uint32_t frames);                                                 // Then pause
uint32_t MCHFramesLeft(void);
void MCHDrawNextFrame(void);
MCHSTATISTICS *MCHGetStatistics(void);
//      snes_cart.c
enum { CAR_LOROM,CAR_HIROM,CAR_EXHIROM,CAR_EXLOROM,CAR_SA1ROM,CAR_SDD1ROM,CAR_SPC7110ROM,CAR_GSUROM };
enum { CHIP_NONE,CHIP_DSP1,CHIP_DSP2,CHIP_DSP3,CHIP_DSP4,CHIP_GSU,CHIP_OBC1,CHIP_SA1,CHIP_SDD1,CHIP_SRTC,CHIP_SPC7110,CHIP_ST010,CHIP_ST018,CHIP_CX4,CHIP_UNKNOWN };
typedef struct {
    uint8_t *rom,*ram;                                                              // The battery's
    uint32_t romSize,ramSize;
    int map,chip;
    bool isPAL,hasBattery,hasClock,isFast;
    char title[22];
} CARTRIDGE;
extern CARTRIDGE cart;
bool CARInsert(const char *name);                                                   // On the storage, "" for none. Then reset it
bool CARInsertData(const char *name,uint8_t *data,uint32_t size);                   // Malloced, and now the cartridge's
bool CARIsCartridge(const char *name);                                              // By the end of its name
const char *CARWhere(void);                                                         // Its name, or ""
const char *CARDescribe(void);                                                      // What it is
const char *CARProblem(void);                                                       // Why it won't work, or ""
bool CARIsIn(void);
void CARReset(void);
void CARMap(void);                                                                  // Put it in the memory
int CARRead(uint32_t address);                                                      // What isn't in the pages. -1 : nothing is there
bool CARWrite(uint32_t address,uint8_t data);
void CARUpdate(void);                                                               // Between frames : the battery's memory is saved
void CARSave(void);                                                                 // Now
void CARSetRegion(int region);                                                      // 0 : as the cartridge says, 1 NTSC, 2 PAL
int CARGetRegion(void);
//
//      What a chip in a cartridge does. Any of them can be NULL.
//
typedef struct {
    void (*reset)(void);
    int (*read)(uint32_t address);                                                  // -1 : nothing is there
    bool (*write)(uint32_t address,uint8_t data);                                   // (42 0B is a DMA channel starting)
    void (*run)(int64_t now);                                                       // Up to a time, each part of a line
    int (*fetch)(int channel,uint32_t address);                                     // A byte for DMA. -1 : as usual
    void (*map)(void);
} CARCHIP;
extern const CARCHIP *carChip;                                                      // NULL if there is none
extern const CARCHIP dsp1Chip,dsp2Chip,obc1Chip,sdd1Chip,gsuChip,sa1Chip,cx4Chip;
uintptr_t SA1CodeAt(uint32_t address);                                               // Where the SA-1's memory is, less that, or 0
uint32_t SA1MainVector(uint32_t address,uint32_t v);                                // What a vector is, if the SA-1 changes it
uint32_t CARMirror(uint32_t address,uint32_t size);                                 // Where it is in memory that repeats
void CARMapROM(int bank,int page,uint32_t at);                                      // 8K of the cartridge's ROM, for a page of a bank
uint8_t *CARAllocate(uint32_t size);                                                // Zeros, in the slower memory
//      snes_pads.c
enum { PAD_R = 0x10,PAD_L = 0x20,PAD_X = 0x40,PAD_A = 0x80,PAD_RIGHT = 0x100,PAD_LEFT = 0x200,PAD_DOWN = 0x400,PAD_UP = 0x800,
       PAD_START = 0x1000,PAD_SELECT = 0x2000,PAD_Y = 0x4000,PAD_B = 0x8000 };
enum { PORT_PAD,PORT_MOUSE,PORT_TAP,PORT_SCOPE,PORT_NOTHING,PORT_KINDS };
#define PADS            (5)
void PADReset(void);
void PADUpdate(void);                                                               // Once a frame
void PADHold(int n,uint32_t buttons);                                               // From control.py, and -press
void PADHoldMouse(int dx,int dy,int buttons);                                       // The same : 1 left, 2 right
void PADSetPort(int port,int kind);                                                 // 0 and 1
int PADGetPort(int port);
const char *PADPortName(int kind);
void PADSetKeys(int layout);                                                        // Some keys are a gamepad too
int PADGetKeys(void);
const char *PADKeysName(int layout);
#define PAD_LAYOUTS     (3)
uint8_t PADRead(int port);                                                          // 4016, 4017 : two bits
void PADStrobe(int on);
void PADSetOut(uint8_t data);                                                       // 4201
void PADAutomatic(uint16_t words[4]);                                               // 4218 to 421F
bool PADGetLight(int *x,int *y);                                                    // Where the Super Scope is looking, if it is in
//      snes_video.c
bool VIDInitialise(void);
bool VIDReady(void);                                                                // The last frame has all been drawn
void VIDFlush(void);                                                                // Wait until it has
void VIDRedraw(void);                                                               // All of the next
void VIDStartFrame(void);
void VIDEndFrame(void);
void VIDSetShape(int shape);                                                        // 0 : square pixels, 1 : as wide as a television's
int VIDGetShape(void);
//      snes_sound.c
bool AUDInitialise(int sampleRate);
void AUDFill(int16_t *stereo,int frames);
int AUDTake(int16_t *stereo,int most);                                              // All there is, for -samples
