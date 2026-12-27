// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_gsu.c
//      Purpose :   The Super FX : the processor in some cartridges, that draws in the cartridge's memory
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      It has 16 registers. R14 is where a byte is being read from the ROM, and R15 is its program counter. An instruction is a byte,
//      and is fetched while the one before it is done, so the one after a jump is done too. ALT1, ALT2, TO, FROM and WITH change what
//      the next one does.
//
//      Code runs from a 512 byte cache, which is kept as it really is : a program can be put there by the main processor, and some
//      change the memory behind it. Drawing keeps 8 dots before they are written.
//
//      The board has about 40 of its cycles for each instruction, so what nearly every instruction uses (the clock, the flags, and which
//      registers) is in local variables while it runs. Times are 32 bits, from "epoch", which moves up each time that it is run.
//
//      It is run some lines ahead of the main processor, which can't use the cartridge's memory while it is working. (In step with it, it
//      did 15 instructions at a time, and on the board each lot had to be fetched into the cache again : it was five times slower.) When it
//      stops, that is kept until it is time. Its time is counted in master clocks. What isn't done : it doesn't stop the main processor from using the memory while it runs.
//

#include <string.h>
#include "common_module.h"
#include "snes_module.h"

enum { F_Z = 0x02,F_CY = 0x04,F_S = 0x08,F_OV = 0x10,F_GO = 0x20,F_ALT1 = 0x100,F_ALT2 = 0x200,F_B = 0x1000,F_IRQ = 0x8000 };
enum { P_TRANSPARENT = 1,P_DITHER = 2,P_HIGH = 4,P_FREEZE = 8,P_OBJECTS = 16 };

#define UNLIKELY(x)     __builtin_expect(!!(x),0)
#define LIKELY(x)       __builtin_expect(!!(x),1)
#define CACHE_SIZE      (512)
#define AHEAD           (8 * 1364)                                                  // 8 lines
#define VERSION         (4)                                                         // GSU2

static uint16_t r[16];
static int from,to;                                                                 // Which registers are used
static int flags;                                                                   // The rest are kept as what they come from :
static uint32_t fZ,fN,fV,fC;                                                        // Z if fZ is 0, N and V are in bit 15, and C is 0 or 1
static uint8_t pipe,pbr,rombr,rambr,cfgr,scbr,scmr,colour,plotMode,latch;
static uint16_t cbr,lastRAM;
static uint8_t cache[CACHE_SIZE];
static bool isIn[CACHE_SIZE / 16];
static bool isFast;
static int64_t epoch;                                                               // The time that these are from :
static int32_t clock,romReady,ramReady;                                             // When it, and what it is reading and writing, is done
static uint8_t romByte;
static bool stopWaits;                                                              // It has stopped, at a time that may not have come yet
static int32_t stopAt;

static uint8_t dots[8];                                                             // 8 dots, and which there are
static int dotsAt,dotsIn;                                                           // Where : y << 8 | x

#define INLINE          static inline __attribute__((always_inline))

INLINE int _Cycle(void) { return isFast ? 1 : 2; }
INLINE int _Access(void) { return isFast ? 5 : 6; }

static uint8_t _Memory(int bank,uint32_t a) {
    if (bank < 0x40) a = (bank << 15) | (a & 0x7FFF);
    else if (bank < 0x60) a |= (bank - 0x40) << 16;
    else return (cart.ram != NULL && (bank & 0xFE) == 0x70) ? cart.ram[(((bank & 1) << 16) | a) & (cart.ramSize - 1)] : 0;
    return cart.rom[(a < cart.romSize) ? a : CARMirror(a,cart.romSize)];
}

INLINE uint8_t *_RAM(uint32_t a) { return cart.ram + (((rambr << 16) | (a & 0xFFFF)) & (cart.ramSize - 1)); }

static int32_t __attribute__((noinline)) KEEPINRAM(_FillCache)(uint32_t a,int32_t now) {
    a &= 0xFFF0;
    for (int i = 0;i < 16;i++) cache[(a + i) & (CACHE_SIZE - 1)] = _Memory(pbr,a + i);
    isIn[(a & (CACHE_SIZE - 1)) >> 4] = true;
    return now + 16 * _Access();
}

INLINE uint8_t _Code(uint32_t a,int32_t *now) {
    a &= 0xFFFF;
    if (((a - cbr) & 0xFFFF) < CACHE_SIZE) {
        if (UNLIKELY(!isIn[(a & (CACHE_SIZE - 1)) >> 4])) *now = _FillCache(a,*now);
        *now += _Cycle();
        return cache[a & (CACHE_SIZE - 1)];
    }
    *now += _Access();
    return _Memory(pbr,a);
}

/**
 * @brief      The first byte that is fetched from 16.
 *
 * @return     The byte, $100 if they aren't in the cache, and the time in the top half
 */
static uint64_t __attribute__((noinline)) KEEPINRAM(_FetchFirst)(uint32_t pc,int32_t now) {
    const uint32_t d = _Code(pc,&now);
    return ((uint64_t)(uint32_t)now << 32) | ((((pc - cbr) & 0xFFFF) < CACHE_SIZE) ? 0 : 0x100) | d;
}

static void _EmptyCache(void) { memset(isIn,0,sizeof(isIn)); }

static void KEEPINRAM(_ReadROM)(int32_t now) {                                                        // R14 has changed
    romByte = _Memory(rombr,r[14]);
    romReady = now + _Access();
}

INLINE uint8_t _ROMByte(int32_t *now) { if (*now < romReady) *now = romReady;return romByte; }
INLINE void _WaitRAM(int32_t *now) { if (*now < ramReady) *now = ramReady; }

INLINE uint32_t _Load8(uint32_t a,int32_t *now) { _WaitRAM(now);*now += _Access();lastRAM = a;return *_RAM(a); }
INLINE uint32_t _Load16(uint32_t a,int32_t *now) { _WaitRAM(now);*now += _Access() * 2;lastRAM = a;return *_RAM(a) | (*_RAM(a ^ 1) << 8); }
INLINE void _Save8(uint32_t a,uint32_t v,int32_t *now) { _WaitRAM(now);ramReady = *now + _Access();lastRAM = a;*_RAM(a) = v; }
INLINE void _Save16(uint32_t a,uint32_t v,int32_t *now) { _WaitRAM(now);ramReady = *now + _Access() * 2;lastRAM = a;*_RAM(a) = v;*_RAM(a ^ 1) = v >> 8; }

// *******************************************************************************************
//
//                                          Drawing
//
// *******************************************************************************************

static inline int _Bits(void) { static const uint8_t bits[4] = { 2,4,4,8 };return bits[scmr & 3]; }

static uint32_t _RowAt(int x,int y) {
    const int height = ((scmr >> 2) & 1) | ((scmr >> 4) & 2);
    uint32_t tile;
    if (height == 3 || (plotMode & P_OBJECTS)) tile = ((y & 0x80) << 2) | ((x & 0x80) << 1) | ((y & 0x78) << 1) | ((x & 0x78) >> 3);
    else tile = (x >> 3) * (16 + height * 4) + (y >> 3);
    return (scbr << 10) + tile * _Bits() * 8 + (y & 7) * 2;
}

/**
 * @brief      Write the dots that there are.
 *
 * @return     The time, once it could
 */
static int32_t KEEPINRAM(_WriteDots)(int32_t now) {
    if (dotsIn == 0) return now;
    const int bits = _Bits();
    const uint32_t at = _RowAt(dotsAt & 0xFF,dotsAt >> 8),mask = cart.ramSize - 1;
    if (now < ramReady) now = ramReady;
    uint32_t left,right;                                                            // dots[0] is at the left, and the lowest byte
    memcpy(&left,dots,4);memcpy(&right,dots + 4,4);
    for (int b = 0;b < bits;b++) {
        uint8_t *const p = cart.ram + ((at + ((b >> 1) << 4) + (b & 1)) & mask);
        const uint32_t l = (left >> b) & 0x01010101,h = (right >> b) & 0x01010101;  // The multiplication brings the four bits together
        const uint32_t v = (((l * 0x08040201) >> 24) << 4 | ((h * 0x08040201) >> 24)) & 0xFF;
        *p = (dotsIn == 0xFF) ? v : (*p & ~dotsIn) | (v & dotsIn);
    }
    ramReady = now + _Access() * bits * ((dotsIn == 0xFF) ? 1 : 2);
    dotsIn = 0;
    return now;
}

INLINE void _Plot(int32_t *now) {
    const int x = r[1] & 0xFF,y = r[2] & 0xFF,is256 = (scmr & 3) == 3;
    if (!(plotMode & P_TRANSPARENT)) {
        const int seen = (is256 && !(plotMode & P_FREEZE)) ? 0xFF : ((scmr & 3) == 0) ? 3 : 15;
        if ((colour & seen) == 0) return;
    }
    int c = colour;
    if ((plotMode & P_DITHER) && !is256) c = ((x ^ y) & 1) ? c >> 4 : c & 15;
    const int at = (y << 8) | (x & 0xF8);
    if (at != dotsAt) { *now = _WriteDots(*now);dotsAt = at; }
    dots[x & 7] = c;dotsIn |= 0x80 >> (x & 7);
    if (dotsIn == 0xFF) *now = _WriteDots(*now);
}

static uint32_t _ReadDot(int32_t *now) {
    *now = _WriteDots(*now);_WaitRAM(now);
    const int x = r[1] & 0xFF,y = r[2] & 0xFF,bits = _Bits();
    const uint32_t at = _RowAt(x,y),mask = cart.ramSize - 1;
    uint32_t v = 0;
    for (int b = 0;b < bits;b++) v |= ((cart.ram[(at + ((b >> 1) << 4) + (b & 1)) & mask] >> (7 - (x & 7))) & 1) << b;
    *now += _Access() * bits;
    return v;
}

INLINE void _SetColour(uint32_t v) {
    if (plotMode & P_HIGH) v = (colour & 0xF0) | ((v >> 4) & 15);
    colour = (plotMode & P_FREEZE) ? (colour & 0xF0) | (v & 15) : v;
}

// *******************************************************************************************
//
//                                      Its instructions
//
// *******************************************************************************************

static uint32_t _Flags(void) {
    return flags | ((fZ == 0) ? F_Z : 0) | (fC ? F_CY : 0) | ((fN & 0x8000) ? F_S : 0) | ((fV & 0x8000) ? F_OV : 0);
}

static void _SetFlags(uint32_t v) {
    flags = v & ~(F_Z | F_CY | F_S | F_OV);
    fZ = !(v & F_Z);fC = (v & F_CY) != 0;fN = (v & F_S) ? 0x8000 : 0;fV = (v & F_OV) ? 0x8000 : 0;
}

/**
 * @brief      Run until a time, or it stops. A jump sets R15, and isJump so that it isn't then moved on.
 */
static void KEEPINRAM(_Run)(int32_t until) {
    bool isJump;
    int32_t now = clock;                                                            // These are the ones above, meanwhile
    uint32_t z = fZ,s = fN,v_ = fV,carry = fC;
    int f = flags;
    uint32_t next = pipe;
    const uint16_t *src = &r[from];
    uint16_t *dst = &r[to];
    uint32_t pc = r[15];                                                            // r[15] is kept the same as this, for what reads it
    uint32_t block = 1;                                                             // The 16 bytes being run, if they are in the cache :
    const uint8_t *code = NULL;                                                     // code[pc] is in it (1 : none are)
    const int32_t each = _Cycle();
    #define SRC             (*src)
    #define NZ(v)           { z = s = (v); }
    #define FETCH           { if (LIKELY((pc & 0xFFF0) == block)) { next = code[pc];now += each; } else { \
                                const uint64_t both = _FetchFirst(pc,now); \
                                next = both & 0xFF;now = both >> 32;block = (both & 0x100) ? 1 : pc & 0xFFF0;code = cache - (pc & ~(CACHE_SIZE - 1)); } }
    #define JUMPED          { pc = r[15];isJump = true; }
    #define SET(n,v)        { const int set_n = (n);r[set_n] = (v);if (UNLIKELY(set_n >= 14)) { if (set_n == 15) JUMPED else _ReadROM(now); } }
    #define DST(v)          { *dst = (v);if (UNLIKELY(dst >= &r[14])) { if (dst == &r[15]) JUMPED else _ReadROM(now); } }
    #define RESULT(v)       { const uint32_t result_v = (v) & 0xFFFF;DST(result_v);NZ(result_v); }
    #define IMMEDIATE(v)    { v = next;pc = (pc + 1) & 0xFFFF;r[15] = pc;FETCH }
    #define ALT             ((f >> 8) & 3)
    #define DONE            { f &= ~(F_ALT1 | F_ALT2 | F_B);src = dst = r; }
    #define ALL(h)          case h: case h + 1: case h + 2: case h + 3: case h + 4: case h + 5: case h + 6: case h + 7: case h + 8: case h + 9: case h + 10: case h + 11
    #define ALL16(h)        ALL(h): case h + 12: case h + 13: case h + 14: case h + 15
    while (now < until) {
        const int op = next,n = op & 15;
        const int32_t began = now;
        FETCH
        isJump = false;
        switch (op) {
            case 0x00:                                                              // STOP
                stopWaits = true;stopAt = began;next = 1;
                now = _WriteDots(now);
                DONE;r[15]++;goto stopped;
            case 0x01: DONE;break;                                                  // NOP
            case 0x02: if (cbr != (r[15] & 0xFFF0)) { cbr = r[15] & 0xFFF0;_EmptyCache();block = 1; } DONE;break; // CACHE
            case 0x03: { const uint32_t v = SRC;carry = v & 1;RESULT(v >> 1);DONE;break; } // LSR
            case 0x04: { const uint32_t v = SRC;const uint32_t c = carry;carry = v >> 15;RESULT((v << 1) | c);DONE;break; } // ROL
            case 0x05: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D: case 0x0E: case 0x0F: { // The branches
                int by;
                bool is = false;
                IMMEDIATE(by);
                switch (op) {
                    case 0x05: is = true;break;
                    case 0x06: is = !((s ^ v_) & 0x8000);break;
                    case 0x07: is = (s ^ v_) & 0x8000;break;
                    case 0x08: is = z != 0;break;
                    case 0x09: is = z == 0;break;
                    case 0x0A: is = !(s & 0x8000);break;
                    case 0x0B: is = s & 0x8000;break;
                    case 0x0C: is = carry == 0;break;
                    case 0x0D: is = carry != 0;break;
                    case 0x0E: is = !(v_ & 0x8000);break;
                    case 0x0F: is = v_ & 0x8000;break;
                }
                if (is) { r[15] = pc + (int8_t)by;JUMPED }
                break;
            }
            ALL16(0x10): if (f & F_B) { SET(n,SRC);DONE; } else dst = &r[n];break;   // TO, or MOVE
            ALL16(0x20): src = dst = &r[n];f |= F_B;break;                          // WITH
            ALL(0x30): if (ALT & 1) _Save8(r[n],SRC,&now); else _Save16(r[n],SRC,&now);DONE;break; // STW, STB
            case 0x3C: r[12]--;NZ(r[12]);if (r[12] != 0) { r[15] = r[13];JUMPED } DONE;break; // LOOP
            case 0x3D: f = (f & ~F_B) | F_ALT1;break;
            case 0x3E: f = (f & ~F_B) | F_ALT2;break;
            case 0x3F: f = (f & ~F_B) | F_ALT1 | F_ALT2;break;
            ALL(0x40): { const uint32_t v = (ALT & 1) ? _Load8(r[n],&now) : _Load16(r[n],&now);DST(v);DONE;break; } // LDW, LDB
            case 0x4C:                                                              // PLOT, RPIX
                if (ALT & 1) { RESULT(_ReadDot(&now)); } else { _Plot(&now);r[1]++; }
                DONE;break;
            case 0x4D: { const uint32_t v = SRC;RESULT((v >> 8) | (v << 8));DONE;break; } // SWAP
            case 0x4E: if (ALT & 1) { now = _WriteDots(now);plotMode = SRC & 31; } else _SetColour(SRC & 0xFF);DONE;break; // COLOR, CMODE
            case 0x4F: RESULT(~SRC);DONE;break;                                     // NOT
            ALL16(0x50): {                                                          // ADD, ADC
                const uint32_t a = SRC,b = (ALT & 2) ? (uint32_t)n : r[n],v = a + b + ((ALT & 1) ? carry : 0);
                carry = v >> 16;v_ = ~(a ^ b) & (b ^ v);RESULT(v);DONE;break;
            }
            ALL16(0x60): {                                                          // SUB, SBC, SUB #, CMP
                const uint32_t a = SRC,b = (ALT == 2) ? (uint32_t)n : r[n],v = a - b - ((ALT == 1) ? !carry : 0);
                carry = !(v >> 31);v_ = (a ^ b) & (a ^ v);
                if (ALT == 3) NZ(v & 0xFFFF) else RESULT(v);
                DONE;break;
            }
            case 0x70: {                                                            // MERGE
                const uint32_t v = (r[7] & 0xFF00) | (r[8] >> 8);
                DST(v);v_ = (v & 0xC0C0) ? 0x8000 : 0;s = (v & 0x8080) ? 0x8000 : 0;carry = (v & 0xE0E0) != 0;z = !(v & 0xF0F0);
                DONE;break;
            }
            case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76: case 0x77: case 0x78: case 0x79: case 0x7A: case 0x7B: case 0x7C: case 0x7D: case 0x7E: case 0x7F: {
                const uint32_t b = (ALT & 2) ? (uint32_t)n : r[n];                  // AND, BIC
                RESULT(SRC & ((ALT & 1) ? ~b : b));DONE;break;
            }
            ALL16(0x80): {                                                          // MULT, UMULT
                const uint32_t a = SRC,b = (ALT & 2) ? (uint32_t)n : r[n];
                RESULT((ALT & 1) ? (a & 0xFF) * (b & 0xFF) : (uint32_t)((int8_t)a * (int8_t)b));
                if (!(cfgr & 0x20)) now += _Cycle();
                DONE;break;
            }
            case 0x90: _Save16(lastRAM,SRC,&now);DONE;break;                             // SBK
            case 0x91: case 0x92: case 0x93: case 0x94: r[11] = r[15] + n;DONE;break; // LINK
            case 0x95: RESULT((uint32_t)(int8_t)SRC);DONE;break;                    // SEX
            case 0x96: {                                                            // ASR, DIV2
                const uint32_t v = SRC;
                carry = v & 1;RESULT((uint32_t)((int16_t)v >> 1) + (((ALT & 1) && v == 0xFFFF) ? 1 : 0));DONE;break;
            }
            case 0x97: { const uint32_t v = SRC,c = carry;carry = v & 1;RESULT((v >> 1) | (c << 15));DONE;break; } // ROR
            case 0x98: case 0x99: case 0x9A: case 0x9B: case 0x9C: case 0x9D:       // JMP, LJMP
                if (ALT & 1) { pbr = r[n] & 0x7F;r[15] = SRC;cbr = r[15] & 0xFFF0;_EmptyCache();block = 1; } else r[15] = r[n];
                JUMPED
                DONE;break;
            case 0x9E: { const uint32_t v = SRC & 0xFF;DST(v);z = v;s = v << 8;DONE;break; } // LOB
            case 0x9F: {                                                            // FMULT, LMULT
                const uint32_t v = (uint32_t)((int16_t)SRC * (int16_t)r[6]);
                if (ALT & 1) r[4] = v;
                carry = (v >> 15) & 1;RESULT(v >> 16);
                now += ((cfgr & 0x20) ? 3 : 7) * _Cycle();
                DONE;break;
            }
            ALL16(0xA0): {                                                          // IBT, LMS, SMS
                int v;
                IMMEDIATE(v);
                if (ALT & 1) SET(n,_Load16(v << 1,&now)) else if (ALT & 2) _Save16(v << 1,r[n],&now); else SET(n,(int8_t)v);
                DONE;break;
            }
            ALL16(0xB0):                                                            // FROM, or MOVES
                if (f & F_B) { const uint32_t v = r[n];RESULT(v);v_ = v << 8;DONE; } else src = &r[n];
                break;
            case 0xC0: { const uint32_t v = SRC >> 8;DST(v);z = v;s = v << 8;DONE;break; } // HIB
            case 0xC1: case 0xC2: case 0xC3: case 0xC4: case 0xC5: case 0xC6: case 0xC7: case 0xC8: case 0xC9: case 0xCA: case 0xCB: case 0xCC: case 0xCD: case 0xCE: case 0xCF: {
                const uint32_t b = (ALT & 2) ? (uint32_t)n : r[n];                  // OR, XOR
                RESULT((ALT & 1) ? SRC ^ b : SRC | b);DONE;break;
            }
            ALL(0xD0): case 0xDC: case 0xDD: case 0xDE: SET(n,r[n] + 1);NZ(r[n]);DONE;break; // INC
            case 0xDF:                                                              // GETC, RAMB, ROMB
                if (ALT == 2) { _WaitRAM(&now);rambr = SRC & 1; } else if (ALT == 3) { _ROMByte(&now);rombr = SRC & 0x7F; } else _SetColour(_ROMByte(&now));
                DONE;break;
            ALL(0xE0): case 0xEC: case 0xED: case 0xEE: SET(n,r[n] - 1);NZ(r[n]);DONE;break; // DEC
            case 0xEF: {                                                            // GETB, GETBH, GETBL, GETBS
                const uint32_t v = _ROMByte(&now),old = SRC;
                switch (ALT) {
                    case 0: DST(v);break;
                    case 1: DST((old & 0xFF) | (v << 8));break;
                    case 2: DST((old & 0xFF00) | v);break;
                    case 3: DST((int8_t)v);break;
                }
                DONE;break;
            }
            ALL16(0xF0): {                                                          // IWT, LM, SM
                int l,h;
                IMMEDIATE(l);IMMEDIATE(h);
                const uint32_t v = l | (h << 8);
                if (ALT & 1) SET(n,_Load16(v,&now)) else if (ALT & 2) _Save16(v,r[n],&now); else SET(n,v);
                DONE;break;
            }
        }
        if (!isJump) { pc = (pc + 1) & 0xFFFF;r[15] = pc; }
    }
stopped:
    clock = now;fZ = z;fN = s;fV = v_;fC = carry;flags = f;pipe = next;
    from = src - r;to = dst - r;
}

// *******************************************************************************************
//
//                                  What the main processor sees
//
// *******************************************************************************************

/**
 * @brief      The times are from a later one now.
 */
static void KEEPINRAM(_MoveEpoch)(int32_t by) {
    epoch += by;clock -= by;stopAt -= by;
    romReady = (romReady > by) ? romReady - by : 0;ramReady = (ramReady > by) ? ramReady - by : 0;
}

#define MOST_AT_ONCE    (0x20000000)

/**
 * @brief      Bring it up to a time, or past it. That it has stopped is only known once it is that time.
 */
static void KEEPINRAM(_RunTo)(int64_t now) {
    if ((flags & F_GO) && !stopWaits && cart.ram != NULL && epoch + clock < now) {
        _MoveEpoch(clock);
        const int64_t until = now - epoch + AHEAD;
        _Run((until > MOST_AT_ONCE) ? MOST_AT_ONCE : until);
    }
    if (stopWaits && epoch + stopAt < now) {
        stopWaits = false;
        flags = (flags & ~F_GO) | F_IRQ;
        if (!(cfgr & 0x80)) MCHCartInterrupt(true);
    }
    if (!(flags & F_GO) && epoch + clock < now) {
        const int64_t left = now - epoch;
        if (left < MOST_AT_ONCE) { clock = left;_MoveEpoch(clock); } else { epoch = now;clock = romReady = ramReady = 0; }
    }
}

static int _Read(uint32_t a) {
    const int bank = a >> 16,at = a & 0xFFFF;
    if ((bank & 0x40) || at < 0x3000 || at >= 0x3300) return -1;
    if (at >= 0x3100) return cache[(at - 0x3100 + cbr) & (CACHE_SIZE - 1)];
    _RunTo(MCHNow());
    if (at < 0x3020) return (at & 1) ? r[(at >> 1) & 15] >> 8 : r[(at >> 1) & 15] & 0xFF;
    switch (at) {
        case 0x3030: return _Flags() & 0xFF;
        case 0x3031: { const int v = _Flags() >> 8;flags &= ~F_IRQ;MCHCartInterrupt(false);return v; }
        case 0x3034: return pbr;
        case 0x3036: return rombr;
        case 0x303B: return VERSION;
        case 0x303C: return rambr;
        case 0x303E: return cbr & 0xFF;
        case 0x303F: return cbr >> 8;
    }
    return 0;
}

static bool _Write(uint32_t a,uint8_t d) {
    const int bank = a >> 16,at = a & 0xFFFF;
    if ((bank & 0x40) || at < 0x3000 || at >= 0x3300) return false;
    _RunTo(MCHNow());
    if (at >= 0x3100) {
        const int to = (at - 0x3100 + cbr) & (CACHE_SIZE - 1);
        cache[to] = d;
        if ((to & 15) == 15) isIn[to >> 4] = true;
        return true;
    }
    if (at < 0x3020) {
        const int n = (at >> 1) & 15;
        if (!(at & 1)) { latch = d;return true; }
        r[n] = (d << 8) | latch;
        if (n == 14) _ReadROM(clock);
        if (n == 15) flags |= F_GO;
        return true;
    }
    switch (at) {
        case 0x3030: {
            const bool was = flags & F_GO;
            _SetFlags((_Flags() & 0xFF00) | d);
            if (was && !(flags & F_GO)) { cbr = 0;_EmptyCache();stopWaits = false;clock = MCHNow() - epoch; }
            if (!(flags & F_GO)) { cbr = 0;_EmptyCache();pipe = 1; }
            break;
        }
        case 0x3031: _SetFlags((_Flags() & 0xFF) | (d << 8));break;
        case 0x3034: pbr = d & 0x7F;_EmptyCache();break;
        case 0x3037: cfgr = d;break;
        case 0x3038: scbr = d;break;
        case 0x3039: isFast = d & 1;break;
        case 0x303A: scmr = d;break;
    }
    return true;
}

static void _Reset(void) {
    memset(r,0,sizeof(r));memset(cache,0,sizeof(cache));_EmptyCache();
    from = to = 0;_SetFlags(0);pipe = 1;
    pbr = rombr = rambr = cfgr = scbr = scmr = colour = plotMode = latch = 0;cbr = lastRAM = 0;isFast = false;
    epoch = MCHClock();clock = romReady = ramReady = 0;stopWaits = false;romByte = 0;dotsIn = 0;dotsAt = -1;
}

/**
 * @brief      The ROM is at 8000 of banks 00 to 3F, and all of it together from bank 40. The memory is at bank 70, and its first 8K
 *             is at 6000 of banks 00 to 3F.
 */
static void _Map(void) {
    for (int bank = 0;bank < 256;bank++) {
        const int low = bank & 0x7F;
        for (int page = 0;page < 8;page++) {
            const uint32_t a = (bank << 16) | (page << C816_PAGE_BITS);
            C816PAGE *const in = &mchReads[a >> C816_PAGE_BITS],*const out = &mchWrites[a >> C816_PAGE_BITS];
            if (low < 0x40) {
                if (page >= 4) CARMapROM(bank,page,(low << 15) | (a & 0x7FFF));
                if (page == 3 && cart.ramSize >= 0x2000) in->base = out->base = (uintptr_t)cart.ram - a;
            } else if (low < 0x60) { CARMapROM(bank,page,((low - 0x40) << 16) | (a & 0xFFFF)); }
            else if (low < 0x7E) {
                in->base = out->base = 0;
                if ((low & 0xFE) == 0x70 && cart.ramSize >= 0x2000) in->base = out->base = (uintptr_t)cart.ram + CARMirror(((low & 1) << 16) | (a & 0xFFFF),cart.ramSize) - a;
            }
        }
    }
}

const CARCHIP gsuChip = { _Reset,_Read,_Write,_RunTo,NULL,_Map };
