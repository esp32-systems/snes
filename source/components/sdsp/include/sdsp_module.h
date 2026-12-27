// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      sdsp_module.h
//      Purpose :   S-DSP, the sound chip : eight voices, noise and an echo
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#pragma once

#include "common_module.h"

#define SDSP_CYCLES         (32)                                                    // Of the SPC700's, for a sample
#define SDSP_VOICES         (8)

void SDSPInitialise(uint8_t *memory);                                               // The 64K
void SDSPReset(void);
void SDSPRunTo(int64_t sample);                                                     // Make all the samples before this one
uint8_t SDSPRead(int reg);                                                          // Run it to now first
void SDSPWrite(int reg,uint8_t data);
uint8_t SDSPPeek(int reg);
int64_t SDSPSample(void);                                                           // The next that it will make
void SDSPSetMuted(int voices);                                                      // A bit for each voice that isn't to be heard
//
//      The machine has this : some samples are made. Left, right.
//
void SDSPOutput(const int16_t *stereo,int count);
