// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_chips.c
//      Purpose :   Three small chips : OBC1, S-DD1 and DSP-2. One or two cartridges have each
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************


#include <string.h>
#include "common_module.h"
#include "snes_module.h"

// *******************************************************************************************
//
//        OBC1 : it puts the two bits of an object that are apart in their place, in the battery's memory
//
// *******************************************************************************************

static uint32_t objBase;
static int objNumber;

static int _ObjectRead(uint32_t a) {
    const uint32_t at = a & 0xFFFF;
    if ((a & 0x400000) || at < 0x6000 || at >= 0x8000 || cart.ram == NULL) return -1;
    if (at >= 0x7FF0 && at < 0x7FF4) return cart.ram[objBase + objNumber * 4 + (at & 3)];
    if (at == 0x7FF4) return cart.ram[objBase + (objNumber >> 2) + 0x200];
    return cart.ram[at & 0x1FFF];
}

static bool _ObjectWrite(uint32_t a,uint8_t d) {
    const uint32_t at = a & 0xFFFF;
    if ((a & 0x400000) || at < 0x6000 || at >= 0x8000 || cart.ram == NULL) return false;
    if (at >= 0x7FF0 && at < 0x7FF4) { cart.ram[objBase + objNumber * 4 + (at & 3)] = d;return true; }
    if (at == 0x7FF4) {
        uint8_t *const p = &cart.ram[objBase + (objNumber >> 2) + 0x200];
        const int shift = (objNumber & 3) * 2;
        *p = (*p & ~(3 << shift)) | ((d & 3) << shift);
        return true;
    }
    if (at == 0x7FF5) objBase = (d & 1) ? 0x1800 : 0x1C00;
    if (at == 0x7FF6) objNumber = d & 0x7F;
    cart.ram[at & 0x1FFF] = d;
    return true;
}

static void _ObjectReset(void) { objBase = 0x1C00;objNumber = 0; }

static void _ObjectMap(void) {
    for (int bank = 0;bank < 256;bank++) if (!(bank & 0x40)) { const int p = (bank << 3) | 3;mchReads[p].base = mchWrites[p].base = 0; }
}

const CARCHIP obc1Chip = { _ObjectReset,_ObjectRead,_ObjectWrite,NULL,NULL,_ObjectMap };

// *******************************************************************************************
//
//        S-DD1 : pictures are unpacked as DMA reads them. Each bit is guessed from those near it, and what is kept
//        is how many guesses were right
//
// *******************************************************************************************

static uint8_t banks[4],always,once;                                                // 4804 to 4807, and 4800 and 4801
static int active = -1;                                                             // The channel that is being unpacked
static bool isNew;
static uint32_t from;                                                               // In the ROM
static int planes,plane,row,validBits,highBits,lowBits;
static uint32_t input;
static uint8_t runs[8],states[32],likely[32];
static uint16_t before[8];

static const uint8_t sizes[33] = { 0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,5,5,6,6,7,7,0,1,2,3,4,5,6,7 };
static const uint8_t ifRight[33] = { 25,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,24,26,27,28,29,30,31,32,24 };
static const uint8_t ifWrong[33] = { 25,1,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,1,2,4,8,12,16,18,22 };

static uint32_t _PackedAt(uint32_t a) { return ((banks[(a >> 20) & 3] & 15) << 20) | (a & 0xFFFFF); }
static uint8_t _Packed(void) { return cart.rom[CARMirror(from++,cart.romSize)]; }

static int _Run(int size) {                                                         // How many are right, and 80 if none of them is wrong
    if (validBits == 0) { input |= _Packed();validBits = 8; }
    input <<= 1;validBits--;
    if (!(input & 0x8000)) return 0x80 + (1 << size);
    const int bits = ((input >> 8) & 0x7F) | (0x7F >> size);
    input <<= size;validBits -= size;
    if (validBits < 0) { input |= _Packed() << -validBits;validBits += 8; }
    int turned = 0;                                                                 // The other way round, and then from the end
    for (int i = 0;i < 7;i++) if (bits & (1 << i)) turned |= 0x40 >> i;
    return 128 - turned;
}

static int _Bit(int p) {
    const int c = ((p & 1) << 4) | ((before[p] & highBits) >> 5) | (before[p] & lowBits),state = states[c],size = sizes[state];
    if ((runs[size] & 0x7F) == 0) runs[size] = _Run(size);
    int bit = likely[c];
    const int left = --runs[size];
    if (left == 0) {
        states[c] = ifWrong[state];bit ^= 1;
        if (state < 2) likely[c] = bit;
    } else if (left == 0x80) states[c] = ifRight[state];
    before[p] = (before[p] << 1) | bit;
    return bit;
}

static void _Begin(void) {
    static const uint8_t planesOf[4] = { 2,8,4,0 };
    static const uint16_t highOf[4] = { 0x1C0,0x180,0x0C0,0x180 };
    const int first = _Packed();
    planes = planesOf[first >> 6];highBits = highOf[(first >> 4) & 3];lowBits = (((first >> 4) & 3) == 3) ? 3 : 1;
    input = (first << 11) | (_Packed() << 3);validBits = 5;
    memset(runs,0,sizeof(runs));memset(before,0,sizeof(before));memset(states,0,sizeof(states));memset(likely,0,sizeof(likely));
    plane = row = 0;
}

static int _Unpack(int channel,uint32_t a) {
    if (channel != active) return -1;
    if (isNew) { isNew = false;from = _PackedAt(a);_Begin(); }
    if (planes == 0) { int v = 0;for (int p = 0;p < 8;p++) v |= _Bit(p) << p;return v; }
    if (!(plane & 1)) {
        for (int i = 0;i < 8;i++) { _Bit(plane);_Bit(plane + 1); }
        return before[plane++] & 0xFF;
    }
    const int v = before[plane--] & 0xFF;
    if (++row == 8) { row = 0;plane = (plane + 2) & (planes - 1); }
    return v;
}

static void _PackMap(void) {
    for (int bank = 0;bank < 256;bank++) for (int page = 0;page < 8;page++) {
        const uint32_t a = (bank << 16) | (page << C816_PAGE_BITS);
        if (bank >= 0xC0) CARMapROM(bank,page,_PackedAt(a));
        else if (!(bank & 0x40) && page >= 4) CARMapROM(bank,page,((bank & 0x3F) << 15) | (a & 0x7FFF));
    }
}

static int _PackRead(uint32_t a) {
    const uint32_t at = a & 0xFFFF;
    if ((a & 0x400000) || at < 0x4800 || at >= 0x4808) return -1;
    return (at == 0x4800) ? always : (at == 0x4801) ? once : (at >= 0x4804) ? banks[at & 3] : 0;
}

static bool _PackWrite(uint32_t a,uint8_t d) {
    const uint32_t at = a & 0xFFFF;
    if (a & 0x400000) return false;
    if (at == 0x420B) {                                                             // A channel is starting
        const bool is = always & once & (1 << d);
        active = is ? d : -1;isNew = is;once &= ~(1 << d);
        return true;
    }
    if (at < 0x4800 || at >= 0x4808) return false;
    if (at == 0x4800) always = d;
    if (at == 0x4801) once = d;
    if (at >= 0x4804) { banks[at & 3] = d;_PackMap(); }
    return true;
}

static void _PackReset(void) {
    for (int i = 0;i < 4;i++) banks[i] = i;
    always = once = 0;active = -1;isNew = false;
    _PackMap();
}

const CARCHIP sdd1Chip = { _PackReset,_PackRead,_PackWrite,NULL,_Unpack,_PackMap };

// *******************************************************************************************
//
//        DSP-2 : pictures of 16 colours, two dots in a byte, for Dungeon Master
//
// *******************************************************************************************

static int command,wanted,count,answers,answerAt,clear;
static bool hasSize;
static uint8_t in[512],out[512];

static void _Tile(void) {                                                           // Dots, to the planes of a tile
    for (int y = 0;y < 8;y++) for (int b = 0;b < 4;b++) {
        int v = 0;
        for (int x = 0;x < 8;x++) v = (v << 1) | ((in[y * 4 + (x >> 1)] >> ((x & 1) ? b : b + 4)) & 1);
        out[y * 2 + (b & 1) + (b >> 1) * 16] = v;
    }
    answers = 32;
}

static int _Dot(int n) { return (n & 1) ? in[n >> 1] & 15 : in[n >> 1] >> 4; }

static void _Finish(int size,int size2) {
    answers = 0;answerAt = 0;
    switch (command) {
        case 0x01: _Tile();break;
        case 0x03: clear = in[0] & 15;break;
        case 0x05:                                                                  // One picture over another
            for (int i = 0;i < size;i++) {
                const int under = in[i],over = in[size + i];
                out[i] = (((over >> 4) == clear) ? under & 0xF0 : over & 0xF0) | (((over & 15) == clear) ? under & 15 : over & 15);
            }
            answers = size;break;
        case 0x06: for (int i = 0;i < size;i++) { const int v = in[size - 1 - i];out[i] = (v << 4) | (v >> 4); } answers = size;break;
        case 0x09: {
            const uint32_t v = (uint32_t)(in[0] | (in[1] << 8)) * (uint32_t)(in[2] | (in[3] << 8));
            for (int i = 0;i < 4;i++) out[i] = v >> (i * 8);
            answers = 4;break;
        }
        case 0x0D:                                                                  // A line of another length
            for (int i = 0;i < size2;i++) {
                const int v = _Dot(i * size / size2);
                out[i >> 1] = (i & 1) ? (out[i >> 1] & 0xF0) | v : v << 4;
            }
            answers = (size2 + 1) >> 1;break;
    }
    command = -1;
}

static void _Send(uint8_t d) {
    static int size,size2;
    if (command < 0) {
        command = d;count = 0;hasSize = false;size = size2 = 0;
        switch (d) {
            case 0x01: wanted = 32;hasSize = true;break;
            case 0x03: wanted = 1;hasSize = true;break;
            case 0x05: case 0x06: wanted = 1;break;
            case 0x09: wanted = 4;hasSize = true;break;
            case 0x0D: wanted = 2;break;
            default: command = -1;break;
        }
        return;
    }
    in[count++] = d;
    if (count < wanted) return;
    if (!hasSize) {
        hasSize = true;count = 0;size = in[0];size2 = in[1];
        wanted = (command == 0x05) ? size * 2 : (command == 0x0D) ? (size + 1) >> 1 : size;
        if (wanted != 0) return;
    }
    _Finish(size,size2);
}

static bool _IsDots(uint32_t a) { return (a & 0x600000) == 0x200000 && (a & 0x8000); }

static int _DotsRead(uint32_t a) {
    if (!_IsDots(a)) return -1;
    if (a & 0x4000) return 0x80;                                                    // It is always ready.
    return (answerAt < answers) ? out[answerAt++] : 0xFF;
}

static bool _DotsWrite(uint32_t a,uint8_t d) {
    if (!_IsDots(a)) return false;
    if (!(a & 0x4000)) _Send(d);
    return true;
}

static void _DotsReset(void) { command = -1;wanted = count = answers = answerAt = clear = 0; }

static void _DotsMap(void) {
    for (uint32_t p = 0;p < 2048;p++) if (_IsDots(p << C816_PAGE_BITS)) mchReads[p].base = mchWrites[p].base = 0;
}

const CARCHIP dsp2Chip = { _DotsReset,_DotsRead,_DotsWrite,NULL,NULL,_DotsMap };
