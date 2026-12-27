// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_cx4.c
//      Purpose :   The CX4 : Capcom's processor in two cartridges, for turning things round and wire pictures
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Its program is in the cartridge's ROM, and is run all at once when it is started, so it is never seen to be busy. Numbers are
//      24 bits. It has tables in a ROM of its own, which are worked out here.
//

#include <math.h>
#include <string.h>
#include "common_module.h"
#include "snes_module.h"

#define RAM_SIZE        (0xC00)
#define MOST            (2000000)                                                   // Instructions, if it has gone wrong
#define WORD24          (0xFFFFFF)

static uint8_t ram[RAM_SIZE];
static uint8_t io[0x200];                                                           // 7E00 to 7FFF, as written
static uint32_t table[1024];
static uint32_t a,mh,ml,busData,busAt,romData,ramData,ramAt,r[16];
static int page,pageNext,pc;
static bool fN,fZ,fC;

#define IO(n)           (io[(n) - 0x7E00])

static void _MakeTable(void) {
    if (table[1] != 0) return;
    for (int i = 0;i < 256;i++) {
        table[i] = (i == 0) ? WORD24 : 0x800000 / i;
        table[0x100 + i] = (uint32_t)(1048576.0 * sqrt(i));
    }
    for (int i = 0;i < 128;i++) {
        const double angle = i * M_PI / 256.0,wave = 16777216.0 * cos(angle);
        table[0x200 + i] = (uint32_t)(16777216.0 * sin(angle));
        table[0x280 + i] = (uint32_t)(8388608.0 * 2.0 / M_PI * asin(i / 128.0));
        table[0x300 + i] = (uint32_t)(65536.0 * tan(angle));
        table[0x380 + i] = (wave >= 16777215.0) ? WORD24 : (uint32_t)wave;
    }
}

static uint32_t _Get(int n) {
    static const uint32_t constants[16] = { 0,0xFFFFFF,0x00FF00,0xFF0000,0x00FFFF,0xFFFF00,0x800000,0x7FFFFF,0x008000,0x007FFF,0xFF7FFF,0xFFFF7F,0x010000,0xFEFFFF,0x000100,0x00FEFF };
    if ((n & 0xF0) == 0x60) return r[n & 15];
    if ((n & 0xF0) == 0x50) return constants[n & 15];
    switch (n) {
        case 0x00: return a;
        case 0x01: return mh;
        case 0x02: return ml;
        case 0x03: return busData;
        case 0x08: return romData;
        case 0x0C: return ramData;
        case 0x13: return busAt;
        case 0x1C: return ramAt;
        case 0x2E: return MCHRead(busAt);
    }
    return 0;
}

static void _Set(int n,uint32_t v) {
    if ((n & 0xF0) == 0x60) { r[n & 15] = v;return; }
    switch (n) {
        case 0x00: a = v;break;
        case 0x01: mh = v;break;
        case 0x02: ml = v;break;
        case 0x03: busData = v;break;
        case 0x08: romData = v;break;
        case 0x0C: ramData = v;break;
        case 0x13: busAt = v;break;
        case 0x1C: ramAt = v;break;
    }
}

static uint32_t _Result(uint32_t v) { v &= WORD24;fZ = v == 0;fN = v >> 23;return v; }
static uint32_t _Add(uint32_t x,uint32_t y) { fC = (x + y) >> 24;return _Result(x + y); }
static uint32_t _Subtract(uint32_t x,uint32_t y) { fC = x >= y;return _Result(x - y); }
static int32_t _Signed(uint32_t v) { return (int32_t)(v << 8) >> 8; }

static void _Run(void) {
    static const uint8_t shifts[4] = { 0,1,8,16 };
    const uint32_t from = IO(0x7F49) | (IO(0x7F4A) << 8) | (IO(0x7F4B) << 16);
    const uint32_t base = ((from >> 1) & 0x3F8000) | (from & 0x7FFF);
    uint32_t stack[8];
    int depth = 0;
    page = IO(0x7F4D) | ((IO(0x7F4E) & 0x7F) << 8);pc = IO(0x7F4F);
    for (int count = 0;count < MOST;count++) {
        const uint32_t at = CARMirror(base + page * 512 + pc * 2,cart.romSize);
        const int op = cart.rom[at] | (cart.rom[at + 1] << 8),kind = op >> 10,middle = (op >> 8) & 3,low = op & 0xFF;
        if (++pc == 256) { pc = 0;page++; }
        const uint32_t v = (kind & 1) ? (uint32_t)low : (kind >= 0x12 && kind < 0x3D) ? _Get(low) : 0; // The immediate ones are odd
        const uint32_t shifted = (a << shifts[middle]) & WORD24;
        const int by = v & 31;
        switch (kind) {
            case 0x02: case 0x03: case 0x04: case 0x05: case 0x0A: case 0x0B: case 0x0C: case 0x0D: { // Jumps, and calls
                const int test = kind & 7;
                if (!((test == 2) || (test == 3 && fZ) || (test == 4 && fC) || (test == 5 && fN))) break;
                if (kind >= 0x0A) stack[depth++ & 7] = (page << 8) | pc;
                if (middle & 2) page = pageNext;
                pc = low;break;
            }
            case 0x09: {                                                            // Skip one
                const bool is = (middle == 1) ? fC : (middle == 2) ? fZ : (middle == 3) ? fN : false;
                if (is == (low & 1) && ++pc == 256) { pc = 0;page++; }
                break;
            }
            case 0x0F: { const uint32_t to = stack[--depth & 7];page = to >> 8;pc = to & 0xFF;break; }
            case 0x10: busAt = (busAt + 1) & WORD24;break;
            case 0x12: case 0x13: _Subtract(v,shifted);break;                       // Compare
            case 0x14: case 0x15: _Subtract(shifted,v);break;
            case 0x16: a = _Result((middle == 1) ? (uint32_t)(int8_t)a : (middle == 2) ? (uint32_t)(int16_t)a : a);break;
            case 0x18: case 0x19: switch (middle) { case 0: a = v;break;case 1: busData = v;break;case 2: busAt = v;break;case 3: pageNext = v & 0x7FFF;break; } break;
            case 0x1A: case 0x1B: {                                                 // Its memory, to a byte of ramData
                const uint32_t to = (kind == 0x1A) ? v & 0xFFF : (ramAt + low) & 0xFFF;
                if (middle < 3) ramData = (ramData & ~(0xFF << (middle * 8))) | ((to < RAM_SIZE ? ram[to] : 0) << (middle * 8));
                break;
            }
            case 0x1C: romData = table[v & 0x3FF];break;
            case 0x1D: romData = table[op & 0x3FF];break;
            case 0x1E: case 0x1F: pageNext = (middle & 1) ? (pageNext & 0xFF) | ((v & 0x7F) << 8) : (pageNext & 0x7F00) | (v & 0xFF);break;
            case 0x20: case 0x21: a = _Add(shifted,v);break;
            case 0x22: case 0x23: a = _Subtract(v,shifted);break;
            case 0x24: case 0x25: a = _Subtract(shifted,v);break;
            case 0x26: case 0x27: { const int64_t m = (int64_t)_Signed(a) * _Signed(v);ml = m & WORD24;mh = (m >> 24) & WORD24;break; }
            case 0x28: case 0x29: a = _Result(~(shifted ^ v));break;
            case 0x2A: case 0x2B: a = _Result(shifted ^ v);break;
            case 0x2C: case 0x2D: a = _Result(shifted & v);break;
            case 0x2E: case 0x2F: a = _Result(shifted | v);break;
            case 0x30: case 0x31: a = _Result((by > 24) ? 0 : a >> by);break;
            case 0x32: case 0x33: a = _Result((uint32_t)(_Signed(a) >> ((by > 24) ? 0 : by)));break;
            case 0x34: case 0x35: a = _Result((by == 0 || by > 24) ? a : (a >> by) | (a << (24 - by)));break;
            case 0x36: case 0x37: a = _Result((by > 24) ? 0 : a << by);break;
            case 0x38: _Set(low,a);break;
            case 0x3A: case 0x3B: {
                const uint32_t to = (kind == 0x3A) ? v & 0xFFF : (ramAt + low) & 0xFFF;
                if (to < RAM_SIZE && middle < 3) ram[to] = ramData >> (middle * 8);
                break;
            }
            case 0x3C: { const uint32_t was = _Get(low);_Set(low,a);a = was;break; }
            case 0x3F: return;                                                      // Stop
        }
    }
    LOG("The CX4 didn't stop");
}

static bool _IsHere(uint32_t at) { return !(at & 0x400000) && (at & 0xE000) == 0x6000; }

static int _Read(uint32_t at) {
    if (!_IsHere(at)) return ((at & 0x780000) == 0x700000 && !(at & 0x8000)) ? 0 : -1;
    at &= 0xFFFF;
    if (at < 0x6000 + RAM_SIZE) return ram[at - 0x6000];
    if (at >= 0x7F80 && at < 0x7FB0) return (r[(at - 0x7F80) / 3] >> (((at - 0x7F80) % 3) * 8)) & 0xFF;
    return (at < 0x7E00 || at == 0x7F5E) ? 0 : IO(at);
}

static bool _Write(uint32_t at,uint8_t d) {
    if (!_IsHere(at)) return false;
    at &= 0xFFFF;
    if (at < 0x6000 + RAM_SIZE) { ram[at - 0x6000] = d;return true; }
    if (at < 0x7E00) return true;
    IO(at) = d;
    if (at >= 0x7F80 && at < 0x7FB0) { const int n = (at - 0x7F80) / 3,s = ((at - 0x7F80) % 3) * 8;r[n] = (r[n] & ~(0xFF << s)) | (d << s); }
    if (at == 0x7F47) {                                                             // Copy to its memory
        uint32_t from = IO(0x7F40) | (IO(0x7F41) << 8) | (IO(0x7F42) << 16);
        const int count = IO(0x7F43) | (IO(0x7F44) << 8),to = IO(0x7F45) | (IO(0x7F46) << 8);
        for (int i = 0;i < count;i++,from++) if (((to + i) & 0xFFF) < RAM_SIZE) ram[(to + i) & 0xFFF] = MCHRead(from & WORD24);
    }
    if (at == 0x7F4F) _Run();
    return true;
}

static void _Reset(void) {
    _MakeTable();
    memset(ram,0,sizeof(ram));memset(io,0,sizeof(io));memset(r,0,sizeof(r));
    a = mh = ml = busData = busAt = romData = ramData = ramAt = 0;page = pageNext = pc = 0;fN = fZ = fC = false;
}

const CARCHIP cx4Chip = { _Reset,_Read,_Write,NULL,NULL,NULL };
