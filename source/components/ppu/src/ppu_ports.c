// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      ppu_ports.c
//      Purpose :   The two picture chips : their ports, as the processor sees them
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#include <string.h>
#include <stdlib.h>
#include "ppu_module.h"
#ifndef RUNTIME
#include "esp_heap_caps.h"
#endif

#define OBJECTS         (544)
#define VERSION_1       (1)                                                         // Of the 5C77
#define VERSION_2       (3)                                                         // and the 5C78

static uint8_t regs[64];
static uint16_t *video;                                                             // 32K words
static uint16_t colours[256];
static uint8_t objects[OBJECTS];
static bool isPAL,field,isLatched,isBlankTime,canUse;                               // canUse : its memory can be written, as it isn't drawing
static int objectAddress,objectFirst,videoAddress,videoStep,colourAddress;
static uint8_t objectLow,colourLow,colourHalf,mode7Old,bus1,bus2;
static uint16_t videoBuffer;
static int16_t matrixA;
static int8_t matrixB;
static int hCount,vCount,hHalf,vHalf;
static int lineNow;
static uint8_t over;                                                                // Too many objects on a line
static int overLine;                                                                // Worked out for the lines before this

bool PPUInitialise(void) {
    #ifdef RUNTIME
    video = calloc(1,0x10000);
    #else
    video = heap_caps_calloc(1,0x10000,MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    #endif
    return video != NULL && PPUDrawInitialise();
}

uint16_t *PPUVideo(void) { return video; }
uint16_t *PPUColours(void) { return colours; }
uint8_t *PPUObjects(void) { return objects; }
uint8_t PPUPeek(int reg) { return regs[reg & 63]; }
int PPURows(void) { return (regs[0x33] & 4) ? 239 : 224; }
bool PPUIsInterlaced(void) { return regs[0x33] & 1; }
bool PPUIsBlank(void) { return regs[0] & 0x80; }

void PPUReset(bool pal) {
    isPAL = pal;
    memset(regs,0,sizeof(regs));memset(colours,0,sizeof(colours));memset(objects,0,sizeof(objects));memset(video,0,0x10000);
    regs[0] = 0x80;objectAddress = objectFirst = videoAddress = colourAddress = 0;videoStep = 1;colourHalf = 0;
    objectLow = colourLow = mode7Old = bus1 = bus2 = 0;videoBuffer = 0;matrixA = 0;matrixB = 0;hCount = vCount = hHalf = vHalf = 0;
    isLatched = field = false;isBlankTime = canUse = true;over = 0;overLine = 0;lineNow = 0;
    PPUSend(PPU_SEND(PPU_RESET,0,0));
}

// *******************************************************************************************
//
//                                      Its memories
//
// *******************************************************************************************

/**
 * @brief      Where the next word is : three ways of turning the address round, for making pictures that aren't in tiles.
 */
static inline int _Where(void) {
    const int a = videoAddress;
    switch ((regs[0x15] >> 2) & 3) {
        case 1: return (a & 0x7F00) | ((a & 0x1F) << 3) | ((a >> 5) & 7);
        case 2: return (a & 0x7E00) | ((a & 0x3F) << 3) | ((a >> 6) & 7);
        case 3: return (a & 0x7C00) | ((a & 0x7F) << 3) | ((a >> 7) & 7);
        default: return a & 0x7FFF;
    }
}

static inline void _PutVideo(int a,uint16_t d) {
    if (!canUse || video[a] == d) return;
    video[a] = d;
    PPUSend(PPU_VIDEO(a,d));
}

void PPUWriteVideo(uint16_t d) {                                         // (The address goes up after either of them)
    const int first = _Where();
    if (regs[0x15] & 0x80) { _PutVideo(first,d);videoAddress = (videoAddress + videoStep) & 0xFFFF;return; }
    _PutVideo(first,(video[first] & 0xFF00) | (d & 0xFF));videoAddress = (videoAddress + videoStep) & 0xFFFF;
    const int second = _Where();
    _PutVideo(second,(video[second] & 0xFF) | (d & 0xFF00));
}

static void _WriteObject(uint8_t d) {
    const int a = objectAddress;
    if (!(a & 1)) objectLow = d;
    if (a < 0x200) {
        if (a & 1) { objects[a - 1] = objectLow;objects[a] = d;PPUSend(PPU_SEND(PPU_OBJECT,a >> 1,objectLow | (d << 8))); }
    } else {
        const int at = 0x200 | (a & 0x1F);
        objects[at] = d;PPUSend(PPU_SEND(PPU_OBJECT,at >> 1,objects[at & ~1] | (objects[at | 1] << 8)));
    }
    objectAddress = (a + 1) & 0x3FF;
}

static void _ObjectAddress(void) { objectFirst = objectAddress = (regs[2] | ((regs[3] & 1) << 8)) << 1; }

// *******************************************************************************************
//
//                                      Writing
//
// *******************************************************************************************

void PPUWrite(int r,uint8_t d) {
    const uint8_t was = regs[r];
    regs[r] = d;
    switch (r) {
        case 0x00:
            if ((was & 0x80) && !(d & 0x80) && lineNow == PPURows() + 1) objectAddress = objectFirst;
            canUse = isBlankTime || (d & 0x80);
            break;
        case 0x02: case 0x03: _ObjectAddress();break;                                 // (The one in front is drawing's)
        case 0x04: _WriteObject(d);return;
        case 0x15: { static const uint8_t steps[4] = { 1,32,128,128 };videoStep = steps[d & 3];return; }
        case 0x16: videoAddress = (videoAddress & 0xFF00) | d;videoBuffer = video[_Where()];return;
        case 0x17: videoAddress = (videoAddress & 0xFF) | (d << 8);videoBuffer = video[_Where()];return;
        case 0x18: {
            const int a = _Where();
            _PutVideo(a,(video[a] & 0xFF00) | d);
            if (!(regs[0x15] & 0x80)) videoAddress = (videoAddress + videoStep) & 0xFFFF;
            return;
        }
        case 0x19: {
            const int a = _Where();
            _PutVideo(a,(video[a] & 0xFF) | (d << 8));
            if (regs[0x15] & 0x80) videoAddress = (videoAddress + videoStep) & 0xFFFF;
            return;
        }
        case 0x21: colourAddress = d;colourHalf = 0;return;
        case 0x22:
            if (colourHalf == 0) { colourLow = d;colourHalf = 1; }
            else {
                const uint16_t c = colourLow | ((d & 0x7F) << 8);
                if (colours[colourAddress] != c) { colours[colourAddress] = c;PPUSend(PPU_SEND(PPU_COLOUR,colourAddress,c)); }
                colourAddress = (colourAddress + 1) & 0xFF;colourHalf = 0;
            }
            return;
        case 0x1B: matrixA = mode7Old | (d << 8);mode7Old = d;break;
        case 0x1C: matrixB = d;mode7Old = d;break;
        case 0x0D: case 0x0E: case 0x1D: case 0x1E: case 0x1F: case 0x20: mode7Old = d;break;
        default:
            if (r >= 0x34) return;
            if (r < 0x0D && was == d) return;                                       // (The rest are written twice, or only some of their bits are.)
            if (r >= 0x23 && r != 0x32 && was == d) return;
            break;
    }
    PPUSend(PPU_SEND(PPU_REGISTER,r,d));
}

// *******************************************************************************************
//
//                                      Reading
//
// *******************************************************************************************

/**
 * @brief      Were there too many objects on a line ? It is only worked out when it is asked for, so the lines since the last
 *             time are looked at with the objects that there are now.
 */
static void _CountObjects(void) {
    static const uint8_t wide[8][2] = { { 8,16 },{ 8,32 },{ 8,64 },{ 16,32 },{ 16,64 },{ 32,64 },{ 16,32 },{ 16,32 } };
    static const uint8_t high[8][2] = { { 8,16 },{ 8,32 },{ 8,64 },{ 16,32 },{ 16,64 },{ 32,64 },{ 32,64 },{ 32,32 } };
    if (regs[0] & 0x80) return;
    const int last = (lineNow > PPURows()) ? PPURows() : lineNow;
    for (;overLine < last;overLine++) {
        int count = 0,tiles = 0;
        for (int i = 0;i < 128;i++) {
            const uint8_t *o = objects + i * 4;
            const int more = objects[0x200 + (i >> 2)] >> ((i & 3) * 2);
            const int large = (more >> 1) & 1,size = regs[1] >> 5;
            const int x = (o[0] | ((more & 1) << 8)),h = high[size][large] >> ((regs[0x33] >> 1) & 1);
            if (((overLine - o[1]) & 0xFF) >= h) continue;
            const int w = wide[size][large],left = (x >= 256) ? x - 512 : x;
            if (left <= -w && x != 256) continue;
            if (++count > 32) { over |= 0x40;break; }
            for (int t = 0;t < w;t += 8) if (left + t > -8 && left + t < 256) tiles++;
        }
        if (tiles > 34) over |= 0x80;
    }
}

int PPURead(int r) {
    switch (r) {
        case 0x34: case 0x35: case 0x36: {
            const int product = matrixA * matrixB;
            return bus1 = product >> ((r - 0x34) * 8);
        }
        case 0x38: {
            const int a = objectAddress;
            objectAddress = (a + 1) & 0x3FF;
            return bus1 = objects[(a < 0x200) ? a : 0x200 | (a & 0x1F)];
        }
        case 0x39: case 0x3A: {
            const uint8_t d = (r == 0x39) ? videoBuffer : videoBuffer >> 8;
            if (((regs[0x15] & 0x80) != 0) == (r == 0x3A)) { videoBuffer = video[_Where()];videoAddress = (videoAddress + videoStep) & 0xFFFF; }
            return bus1 = d;
        }
        case 0x3B:
            if (colourHalf == 0) { colourHalf = 1;return bus2 = colours[colourAddress]; }
            colourHalf = 0;bus2 = (bus2 & 0x80) | (colours[colourAddress] >> 8);colourAddress = (colourAddress + 1) & 0xFF;
            return bus2;
        case 0x3C: bus2 = hHalf ? ((bus2 & 0xFE) | (hCount >> 8)) : hCount;hHalf ^= 1;return bus2;
        case 0x3D: bus2 = vHalf ? ((bus2 & 0xFE) | (vCount >> 8)) : vCount;vHalf ^= 1;return bus2;
        case 0x3E: _CountObjects();return bus1 = over | (bus1 & 0x10) | VERSION_1;
        case 0x3F: {
            bus2 = (field ? 0x80 : 0) | (isLatched ? 0x40 : 0) | (bus2 & 0x20) | (isPAL ? 0x10 : 0) | VERSION_2;
            isLatched = false;hHalf = vHalf = 0;
            return bus2;
        }
        case 0x04: case 0x05: case 0x06: case 0x08: case 0x09: case 0x0A: case 0x14: case 0x15: case 0x16: case 0x18: case 0x19: case 0x1A:
        case 0x24: case 0x25: case 0x26: case 0x28: case 0x29: case 0x2A: return bus1;
        default: return -1;
    }
}

void PPULatch(int h,int v) { hCount = h;vCount = v;isLatched = true; }

// *******************************************************************************************
//
//                                      Time
//
// *******************************************************************************************

void PPUSetTime(int line,bool isBlank) { lineNow = line;isBlankTime = isBlank;canUse = isBlank || (regs[0] & 0x80); }

void PPUStartFrame(bool f) {
    field = f;over = 0;overLine = 0;
    PPUSend(PPU_SEND(PPU_FRAME,(PPURows() == 239 ? 4 : 0) | (field ? 2 : 0) | (PPUIsInterlaced() ? 1 : 0),0));
}

void PPUStartBlank(void) {
    if (!(regs[0] & 0x80)) objectAddress = objectFirst;
    PPUSend(PPU_SEND(PPU_END,0,0));
}

void PPULine(int line,bool draw) { if (draw) PPUSend(PPU_SEND(PPU_LINE,0,line)); }
