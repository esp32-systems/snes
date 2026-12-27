// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_sa1.c
//      Purpose :   The SA-1 : a second 65C816 in some cartridges, with 2K of memory, DMA, sums and timers
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      It is c816_execute.h again, three times as fast as the main one, with its own map of the memory. Both see the ROM, the
//      battery's memory ("BW-RAM") and the 2K ("I-RAM"), at 3000 of banks 00 to 3F. It is run up to the time that it is now at each
//      part of a line, and when the main processor uses a register of it, or the 2K.
//
//      What isn't done : waiting when both use the same memory, and protecting memory from being written to.
//

#include <stdlib.h>
#include <string.h>
#include "common_module.h"
#include "snes_module.h"

#define IRAM_SIZE       (0x800)
#define QUICK           (2)                                                         // Master clocks : 10.74MHz
#define BW_COST         (4)
#define PAGE            (1 << C816_PAGE_BITS)
#define DOTS            (341)                                                       // Of its timer, in a line

static C816STATE cpu;
static C816PAGE *reads = NULL,*writes;                                              // Its pages. (32K : in the slower memory on the board)
static uint8_t iram[IRAM_SIZE + 8];
static uint8_t io[0x60];                                                            // 2200 to 225F, as written
static int64_t clock;                                                               // Where it has been run to
static bool isRunning;
static uint8_t snesFlags,flags;                                                     // 2300 and 2301's bits 4 to 7
static int64_t sum;
static bool isOver;
static uint32_t bitAt;                                                              // Of the variable length data
static int64_t timerBegan,timerAt;                                                  // When it was 0, and when it next interrupts
static uint16_t latchedH,latchedV;
static int ccLine;                                                                  // Of character conversion 2
static bool isConverting;                                                           // Character conversion 1 is going on

#define IO(r)           (io[(r) - 0x2200])
#define IO16(r)         (IO(r) | (IO((r) + 1) << 8))
#define IO24(r)         (IO16(r) | (IO((r) + 2) << 16))
#define NOW(c)          (clock - (c)->left - (c)->kept)

static uint32_t _ReadAt(C816STATE *c,uint32_t a);
static void _WriteAt(C816STATE *c,uint32_t a,uint8_t d);
static uint32_t _Vector(uint32_t a);

#define C816_NAME(x)    _SA1##x
#define C816_READS      reads
#define C816_WRITES     writes
#define C816_READ_AT    _ReadAt
#define C816_WRITE_AT   _WriteAt
#define C816_CODE_BASE  SA1CodeAt
#define C816_VECTOR(v,a) { v = _Vector(a);left -= QUICK * 2; }
#define C816_LOW        iram
#define C816_LOW_SIZE   (IRAM_SIZE)
#define C816_LOW_COST   QUICK
#define C816_INTERNAL   QUICK
#define C816_FAST       __attribute__((hot))
#define C816_SLOW       __attribute__((noinline))
#include "c816_execute.h"

/**
 * @brief      Where code in the 2K is. 0 : it isn't there. For both processors, but only this one has it at 0 as well.
 */
uintptr_t SA1CodeAt(uint32_t a) {
    const int at = a & 0xFFFF;
    return (!(a & 0x400000) && ((at >= 0x3000 && at < 0x3800) || at < 0x800)) ? (uintptr_t)iram + (at & (IRAM_SIZE - 1)) - a : 0;
}

static uint32_t _Vector(uint32_t a) {
    switch (a & 0xFFFE) {
        case 0xFFEA: case 0xFFFA: return IO16(0x2205);
        case 0xFFFC: return IO16(0x2203);
        case 0xFFEE: case 0xFFFE: return IO16(0x2207);
    }
    const uint32_t at = CARMirror(a & 0x7FFF,cart.romSize);
    return cart.rom[at] | (cart.rom[at + 1] << 8);
}

/**
 * @brief      The main processor's, which it can change
 */
uint32_t SA1MainVector(uint32_t a,uint32_t v) {
    a &= 0xFFFE;
    if ((IO(0x2209) & 0x10) && a == 0xFFEA) return IO16(0x220C);
    if ((IO(0x2209) & 0x40) && a == 0xFFEE) return IO16(0x220E);
    return v;
}

static void _Interrupts(void) {
    const int was = cpu.irq;
    cpu.irq = (flags & IO(0x220A) & 0xE0) != 0;
    if (cpu.irq && !was) C816Look(&cpu);
    MCHCartInterrupt((snesFlags & IO(0x2201) & 0xA0) != 0);
}

// *******************************************************************************************
//
//                                          Its timer
//
// *******************************************************************************************

static int _Lines(void) { return cart.isPAL ? 312 : 262; }

/**
 * @brief      When it next interrupts, after a time.
 */
static void _PlanTimer(int64_t now) {
    timerAt = INT64_MAX;
    const int mode = IO(0x2210),h = IO16(0x2212) & 0x1FF,v = IO16(0x2214) & 0x1FF;
    if (!(mode & 3)) return;
    int64_t every,first;
    if (mode & 0x80) { every = 0x40000;first = (v << 9) | h; }
    else {
        every = (int64_t)DOTS * ((mode & 2) ? _Lines() : 1);
        first = ((mode & 1) ? h : 0) + ((mode & 2) ? v * DOTS : 0);
        if (first >= every) return;
    }
    const int64_t dots = (now - timerBegan) >> 2;
    int64_t next = (dots / every) * every + first;
    if (next <= dots) next += every;
    timerAt = timerBegan + next * 4;
}

static void _LatchTimer(int64_t now) {
    const int64_t dots = (now - timerBegan) >> 2;
    if (IO(0x2210) & 0x80) { latchedH = dots & 0x1FF;latchedV = (dots >> 9) & 0x1FF; }
    else { latchedH = dots % DOTS;latchedV = dots / DOTS % _Lines(); }
}

// *******************************************************************************************
//
//                              Its memory, sums, DMA and registers
//
// *******************************************************************************************

/**
 * @brief      Where in the ROM an address is : the four 1M pieces can be moved. -1 : not in it
 */
static int32_t _ROMAt(uint32_t a) {
    const int bank = a >> 16;
    if (bank >= 0xC0) return ((IO(0x2220 + ((bank >> 4) & 3)) & 7) << 20) | (a & 0xFFFFF);
    if ((bank & 0x40) || !(a & 0x8000)) return -1;
    const int part = ((bank >> 6) & 2) | ((bank >> 5) & 1),r = IO(0x2220 + part);
    return (((r & 0x80) ? r & 7 : part) << 20) | ((bank & 0x1F) << 15) | (a & 0x7FFF);
}

static uint32_t _BW(uint32_t at) { return (cart.ramSize != 0) ? at & (cart.ramSize - 1) : 0; }

/**
 * @brief      Where a dot is in the battery's memory, when each has an address
 */
static uint32_t _DotAt(uint32_t dot,int *shift,int *mask) {
    if (IO(0x223F) & 0x80) { *shift = (dot & 3) * 2;*mask = 3;return _BW(dot >> 2); }
    *shift = (dot & 1) * 4;*mask = 15;
    return _BW(dot >> 1);
}

static uint8_t _Get(uint32_t a) {                                                   // Any memory, without registers
    const uint32_t at = a & 0xFFFF,bank = a >> 16;
    const int32_t rom = _ROMAt(a);
    int shift,mask;
    if (rom >= 0) return cart.rom[CARMirror(rom,cart.romSize)];
    if (cart.ram != NULL) {
        if ((bank & 0xF0) == 0x40) return cart.ram[_BW(a & 0xFFFFF)];
        if ((bank & 0xF0) == 0x60) { const uint32_t w = _DotAt(a & 0xFFFFF,&shift,&mask);return (cart.ram[w] >> shift) & mask; }
        if (!(bank & 0x40) && at >= 0x6000 && at < 0x8000) {
            const int m = IO(0x2225);
            if (m & 0x80) { const uint32_t w = _DotAt(((m & 0x7F) << 13) | (at & 0x1FFF),&shift,&mask);return (cart.ram[w] >> shift) & mask; }
            return cart.ram[_BW(((m & 0x1F) << 13) | (at & 0x1FFF))];
        }
    }
    return (!(bank & 0x40) && (at < 0x800 || (at >= 0x3000 && at < 0x3800))) ? iram[at & (IRAM_SIZE - 1)] : 0;
}

static void _Sum(void) {
    const int32_t a = (int16_t)IO16(0x2251);
    switch (IO(0x2250) & 3) {
        case 0: sum = (uint32_t)(a * (int16_t)IO16(0x2253));break;
        case 1: {
            const int32_t b = IO16(0x2253);
            if (b == 0) { sum = 0;break; }
            int32_t left = a % b;
            if (left < 0) left += b;
            sum = (uint32_t)((((uint32_t)left & 0xFFFF) << 16) | ((uint32_t)((a - left) / b) & 0xFFFF));
            IO(0x2251) = IO(0x2252) = 0;break;
        }
        default:
            sum += a * (int16_t)IO16(0x2253);
            isOver = sum >= ((int64_t)1 << 39) || sum < -((int64_t)1 << 39);
            sum = (int64_t)((uint64_t)sum << 24) >> 24;break;
    }
    IO(0x2253) = IO(0x2254) = 0;
}

static int _ColourBits(void) { static const uint8_t bits[4] = { 8,4,2,2 };return bits[IO(0x2231) & 3]; }

/**
 * @brief      Part of the memory to another, at once
 */
static void _Copy(void) {
    const int control = IO(0x2230),count = IO16(0x2238);
    uint32_t from = IO24(0x2232),to = IO24(0x2235);
    for (int i = 0;i < count;i++,from++,to++) {
        uint8_t v = 0;
        switch (control & 3) {
            case 0: { const int32_t at = _ROMAt(from & 0xFFFFFF);v = (at >= 0) ? cart.rom[CARMirror(at,cart.romSize)] : 0;break; }
            case 1: v = (cart.ram != NULL) ? cart.ram[_BW(from)] : 0;break;
            case 2: v = iram[from & (IRAM_SIZE - 1)];break;
        }
        if (!(control & 4)) iram[to & (IRAM_SIZE - 1)] = v; else if (cart.ram != NULL) cart.ram[_BW(to)] = v;
    }
    cpu.left -= count * ((control & 7) == 0 ? QUICK : BW_COST);
    flags |= 0x20;_Interrupts();
}

/**
 * @brief      Eight dots, lowest bits first, to the planes of a tile
 */
static void _ToPlanes(const uint8_t *dots,int bits,uint32_t to) {
    for (int b = 0;b < bits;b++) {
        int v = 0;
        for (int i = 0;i < 8;i++) v = (v << 1) | ((dots[i] >> b) & 1);
        iram[(to + ((b >> 1) << 4) + (b & 1)) & (IRAM_SIZE - 1)] = v;
    }
}

/**
 * @brief      The main processor's DMA reads a picture from the battery's memory as tiles. Each is made as its first byte is asked for.
 */
static int _Fetch(int channel,uint32_t a) {
    if (!isConverting || (a & 0xF00000) != 0x400000 || cart.ram == NULL) return -1;
    const int bits = _ColourBits(),size = bits * 8,across = 1 << ((IO(0x2231) >> 2) & 7);
    const uint32_t to = IO16(0x2235),from = IO24(0x2232);
    if ((a & (size - 1)) == 0) {
        const uint32_t tile = ((a - from) & 0xFFFFF) / size;
        uint32_t at = from + (tile / across) * 8 * across * bits + (tile % across) * bits;
        for (int y = 0;y < 8;y++,at += across * bits) {
            uint8_t dots[8];
            for (int x = 0;x < 8;x++) { const int bit = x * bits;dots[x] = cart.ram[_BW(at + (bit >> 3))] >> (bit & 7); }
            _ToPlanes(dots,bits,to + y * 2);
        }
    }
    return iram[(to + (a & (size - 1))) & (IRAM_SIZE - 1)];
}

static void _MapPages(void) {
    for (uint32_t p = 0;p < C816_PAGES;p++) {
        const uint32_t a = p << C816_PAGE_BITS,bank = a >> 16,at = a & 0xFFFF;
        const int32_t rom = _ROMAt(a);
        C816PAGE in = { 0,QUICK },out = { 0,QUICK };
        if (rom >= 0) {
            in.base = (uintptr_t)cart.rom + CARMirror(rom,cart.romSize) - a;
            CARMapROM(bank,at >> C816_PAGE_BITS,rom);
        } else if (cart.ramSize >= PAGE) {
            const uintptr_t ram = (uintptr_t)cart.ram - a;
            if ((bank & 0xF0) == 0x40) {
                in = out = (C816PAGE){ ram + _BW(a & 0xFFFFF),BW_COST };
                mchReads[p].base = mchWrites[p].base = in.base;
            }
            if ((bank & 0xF0) == 0x60) in.cost = out.cost = BW_COST;
            if (!(bank & 0x40) && at == 0x6000) {
                in = out = (C816PAGE){ (IO(0x2225) & 0x80) ? 0 : ram + _BW((IO(0x2225) & 0x1F) << 13),BW_COST };
                mchReads[p].base = mchWrites[p].base = ram + _BW((IO(0x2224) & 0x1F) << 13);
            }
        }
        reads[p] = in;writes[p] = out;
    }
}

/**
 * @brief      A register is written, by either of them.
 */
static void _SetRegister(uint32_t r,uint8_t d,int64_t now) {
    if (r >= 0x2260) return;
    const uint8_t was = IO(r);
    IO(r) = d;
    switch (r) {
        case 0x2200:
            if ((was & 0x20) && !(d & 0x20)) { C816ResetState(&cpu,IO16(0x2203));cpu.left = cpu.kept = 0; }
            isRunning = !(d & 0x60);
            if (d & 0x80) flags |= 0x80;
            if (d & 0x10) { flags |= 0x10;if (IO(0x220A) & 0x10) { cpu.nmi = true;C816Look(&cpu); } }
            _Interrupts();break;
        case 0x2201: case 0x220A: _Interrupts();break;
        case 0x2202: snesFlags &= ~(d & 0xA0);_Interrupts();break;
        case 0x2209: if (d & 0x80) { snesFlags |= 0x80;_Interrupts(); } break;
        case 0x220B: flags &= ~(d & 0xF0);_Interrupts();break;
        case 0x2210: case 0x2212: case 0x2213: case 0x2214: case 0x2215: _PlanTimer(now);break;
        case 0x2211: timerBegan = now;_PlanTimer(now);break;
        case 0x2220: case 0x2221: case 0x2222: case 0x2223: case 0x2224: case 0x2225: if (was != d) _MapPages();break;
        case 0x2230: if (!(d & 0x80)) ccLine = 0;break;
        case 0x2231: if (d & 0x80) isConverting = false;break;
        case 0x2236:
            if ((IO(0x2230) & 0xA4) == 0x80) _Copy();
            if ((IO(0x2230) & 0xB0) == 0xB0) { isConverting = true;snesFlags |= 0x20;_Interrupts(); }
            break;
        case 0x2237: if ((IO(0x2230) & 0xA4) == 0x84) _Copy();break;
        case 0x2247: case 0x224F:
            if ((IO(0x2230) & 0xB0) == 0xA0) {
                const int bits = _ColourBits();
                _ToPlanes(&IO(0x2240) + (ccLine & 1) * 8,bits,(IO16(0x2235) & ~(bits * 16 - 1)) + (ccLine >> 3) * bits * 8 + (ccLine & 7) * 2);
                ccLine = (ccLine + 1) & 15;
            }
            break;
        case 0x2250: if (d & 2) sum = 0;break;
        case 0x2254: _Sum();break;
        case 0x2258: bitAt += (d & 15) ? d & 15 : 16;break;
        case 0x225B: bitAt = 0;break;
    }
}

static int _GetRegister(uint32_t r,int64_t now) {
    switch (r) {
        case 0x2300: return snesFlags | (IO(0x2209) & 0x5F);
        case 0x2301: return flags | (IO(0x2200) & 15);
        case 0x2302: _LatchTimer(now);return latchedH & 0xFF;
        case 0x2303: return latchedH >> 8;
        case 0x2304: return latchedV & 0xFF;
        case 0x2305: return latchedV >> 8;
        case 0x2306: case 0x2307: case 0x2308: case 0x2309: case 0x230A: return (sum >> ((r - 0x2306) * 8)) & 0xFF;
        case 0x230B: return isOver ? 0x80 : 0;
        case 0x230C: case 0x230D: {
            const uint32_t a = IO24(0x2259) + (bitAt >> 3);
            const uint32_t v = (_Get(a) | (_Get(a + 1) << 8) | (_Get(a + 2) << 16)) >> (bitAt & 7);
            if (r == 0x230C) return v & 0xFF;
            if (IO(0x2258) & 0x80) bitAt += (IO(0x2258) & 15) ? IO(0x2258) & 15 : 16;
            return (v >> 8) & 0xFF;
        }
        case 0x230E: return 1;
    }
    return -1;
}

static uint32_t _ReadAt(C816STATE *c,uint32_t a) {
    const uint32_t at = a & 0xFFFF;
    c->left -= reads[a >> C816_PAGE_BITS].cost;
    if (!(a & 0x400000) && at >= 0x2200 && at < 0x2400) { const int v = _GetRegister(at,NOW(c));return (v < 0) ? _C816Bus(c,a) : (uint32_t)v; }
    return _Get(a);
}

static void _WriteAt(C816STATE *c,uint32_t a,uint8_t d) {
    const uint32_t at = a & 0xFFFF,bank = a >> 16;
    c->left -= writes[a >> C816_PAGE_BITS].cost;
    uint32_t dot;
    if (!(bank & 0x40)) {
        if (at < 0x800 || (at >= 0x3000 && at < 0x3800)) { iram[at & (IRAM_SIZE - 1)] = d;return; }
        if (at >= 0x2200 && at < 0x2400) { _SetRegister(at,d,NOW(c));return; }
        if (at < 0x6000 || at >= 0x8000 || cart.ram == NULL) return;
        if (!(IO(0x2225) & 0x80)) { cart.ram[_BW(((IO(0x2225) & 0x1F) << 13) | (at & 0x1FFF))] = d;return; }
        dot = ((IO(0x2225) & 0x7F) << 13) | (at & 0x1FFF);
    } else {
        if ((bank & 0xF0) != 0x60 || cart.ram == NULL) return;
        dot = a & 0xFFFFF;
    }
    int shift,mask;
    const uint32_t w = _DotAt(dot,&shift,&mask);
    cart.ram[w] = (cart.ram[w] & ~(mask << shift)) | ((d & mask) << shift);
}

// *******************************************************************************************
//
//                                  What the main processor sees
//
// *******************************************************************************************

static void _RunTo(int64_t now) {
    while (clock < now) {
        const int64_t next = (timerAt < now) ? timerAt : now;
        if (next > clock) {
            if (isRunning) cpu.left += (int)(next - clock); else cpu.left = 0;
            clock = next;
            if (cpu.left > 0) _SA1Execute(&cpu);
        }
        if (clock >= timerAt) { flags |= 0x40;_Interrupts();_PlanTimer(clock); }
    }
}

static int _Read(uint32_t a) {
    const uint32_t at = a & 0xFFFF;
    if (a & 0x400000) return -1;
    if (at >= 0x3000 && at < 0x3800) { _RunTo(MCHNow());return iram[at & (IRAM_SIZE - 1)]; }
    if (at < 0x2300 || at >= 0x2400) return -1;
    _RunTo(MCHNow());
    return _GetRegister(at,clock);
}

static bool _Write(uint32_t a,uint8_t d) {
    const uint32_t at = a & 0xFFFF;
    if (a & 0x400000) return false;
    if (at >= 0x3000 && at < 0x3800) { _RunTo(MCHNow());iram[at & (IRAM_SIZE - 1)] = d;return true; }
    if (at < 0x2200 || at >= 0x2300) return false;
    _RunTo(MCHNow());_SetRegister(at,d,clock);
    return true;
}

static void _Reset(void) {
    memset(io,0,sizeof(io));memset(iram,0,sizeof(iram));
    IO(0x2200) = 0x20;IO(0x2221) = 1;IO(0x2222) = 2;IO(0x2223) = 3;IO(0x2228) = 0xFF;
    snesFlags = flags = 0;sum = 0;isOver = isRunning = isConverting = false;bitAt = 0;ccLine = 0;
    clock = timerBegan = MCHClock();timerAt = INT64_MAX;
    C816ResetState(&cpu,0);cpu.left = cpu.kept = 0;
    if (reads != NULL) _MapPages();
}

static void _Map(void) {
    if (reads == NULL) { reads = (C816PAGE *)CARAllocate(sizeof(C816PAGE) * C816_PAGES * 2);writes = reads + C816_PAGES; }
    _MapPages();
}

const CARCHIP sa1Chip = { _Reset,_Read,_Write,_RunTo,_Fetch,_Map };
