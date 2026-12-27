// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_memory.c
//      Purpose :   The processor's memory, the 5A22's registers and DMA, and a frame of lines
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Time is in master clocks, 21.477MHz. A line is 1364 of them, and 262 lines are a frame (312 in Europe). The processor is run
//      from one thing to the next : in a line they are the picture's (all of it, when it is about half shown), the memory's refresh,
//      and HDMA, and an interrupt can be anywhere. c816.left is how far it is from the time it is being run to, "target".
//
//      A byte takes 6 clocks, 8 or 12, by where it is. The pages (cpu65816.h) say which, and where the memory is. What isn't in a
//      page is a register, or a chip in the cartridge, and _ReadAt() and _WriteAt() do it.
//
//      The sound's processor has a clock of its own. It is brought up to now when one of its four ports is used, and each line.
//

#include <string.h>
#include <stdlib.h>
#include "common_module.h"
#include "snes_module.h"
#include "ppu_module.h"
#include "spc700_module.h"
#include "sdsp_module.h"
#ifdef CPU_DEBUGGER
#include "c816_debugger.h"
#endif

#define WORK            (0x20000)                                                   // Its memory
#define SLOW            (8)
#define QUICK           (6)
#define SLOWEST         (12)

#define PICTURE_AT      (512)                                                       // In a line
#define REFRESH_AT      (538)
#define REFRESH_TIME    (40)
#define HDMA_AT         (1104)
#define BLANK_FROM      (1096)                                                      // The horizontal blank
#define BLANK_TO        (4)
#define NMI_AT          (12)
#define PADS_AT         (130)                                                       // The pads are read this long after the vertical blank starts,
#define PADS_TIME       (4224)                                                      // and it takes this long
#define SOUND_LINES     (8)                                                         // The sound is made each so many lines
#define SOUND_CLOCK     (MCH_SOUND_RATE * SDSP_CYCLES)
#define MOST_TIMES      (8)                                                         // Turbo

C816STATE c816;
C816PAGE mchReads[C816_PAGES],mchWrites[C816_PAGES];
static uint8_t *work = NULL;
static int64_t target = 0;                                                          // The time when c816.left is 0
static int64_t lineAt = 0;                                                          // When this line started
static int64_t interruptAt = INT64_MAX;                                             // The next from H and V, in this line
static int line = 0;
static bool field = false,isBlank = false;
static int turbo = 0,times = 1;

static uint8_t regs[32];                                                            // 4200 to 421F, as last written
static uint16_t quotient,product;
static uint16_t automatic[4];                                                       // The pads
static int64_t padsUntil = 0;
static int64_t blankAt = INT64_MAX;                                                 // When the blank will start, in the line before it
static bool isBlankSeen;                                                            // An instruction which began before that has read its flag
static bool nmiFlag,timerFlag;
static uint32_t workAddress;                                                        // 2181 to 2183
static uint8_t channels[8][16];                                                     // DMA's registers, 43x0 to 43xF
static int dmaChannels = 0,dmaIndex = 0;                                            // Those still to do
static bool dmaIsStarted = false;
static int hdmaActive = 0,hdmaMoves = 0;                                            // Not finished, and does something in the next line
static int64_t soundAt = 0,soundClock = 0;                                          // The sound's clock at a time, for working out others
static uint64_t soundPart = 0,soundRatio;

#define NOW(c)          (target - (c)->left - (c)->kept - (c)->apart)

static uint32_t _ReadAt(C816STATE *c,uint32_t a);
static int _CodeAt(uint32_t a);
static void _WriteAt(C816STATE *c,uint32_t a,uint8_t d);

#define C816_NAME(x)    MCH##x
#define C816_READS      mchReads
#define C816_WRITES     mchWrites
#define C816_READ_AT    _ReadAt
#define C816_WRITE_AT   _WriteAt
#define C816_CODE_AT    _CodeAt
#define C816_CODE_BASE(a) ((carChip == &sa1Chip && (a & 0xF000) == 0x3000) ? SA1CodeAt(a) : 0)
#define C816_VECTOR(v,a) { LOW16(v,a);if (UNLIKELY(carChip == &sa1Chip)) v = SA1MainVector(a,v); }
#define C816_LOW        work
#define C816_LOW_SIZE   (0x2000)
#define C816_LOW_COST   SLOW
#define C816_INTERNAL   QUICK
#ifdef RUNTIME
#define C816_FAST
#define C816_SLOW       __attribute__((noinline))
#else
#define C816_FAST       __attribute__((hot)) IRAM_ATTR
#define C816_SLOW       __attribute__((noinline))
#endif
#include "c816_execute.h"

// *******************************************************************************************
//
//                                      Interrupts, and time
//
// *******************************************************************************************

int64_t KEEPINRAM(MCHNow)(void) { return NOW(&c816); }
int64_t MCHClock(void) { return target; }
int MCHGetLine(void) { return line; }
bool MCHIsPAL(void) { return CARGetRegion() == 2 || (CARGetRegion() == 0 && cart.isPAL); }

static int _Lines(void) { return (MCHIsPAL() ? 312 : 262) + ((PPUIsInterlaced() && !field) ? 1 : 0); }
int MCHFrameTime(void) { return (int)((int64_t)(MCHIsPAL() ? 312 : 262) * MCH_LINE * 1000000 / (MCHIsPAL() ? MCH_CLOCK_PAL : MCH_CLOCK_NTSC)); }

static void _SetTimer(bool on) { timerFlag = on;if (on) c816.irq |= 1; else c816.irq &= ~1; }

void KEEPINRAM(MCHCartInterrupt)(bool on) {
    if (on) { if (!(c816.irq & 2)) { c816.irq |= 2;C816Look(&c816); } } else c816.irq &= ~2;
}

/**
 * @brief      When H and V next make an interrupt in this line, if they do. The registers may just have changed, in the middle of an
 *             instruction, so it may be sooner than the processor is being run to.
 */
static void KEEPINRAM(_PlanInterrupt)(int64_t now) {
    const int how = (regs[0] >> 4) & 3,h = regs[7] | ((regs[8] & 1) << 8),v = regs[9] | ((regs[10] & 1) << 8);
    interruptAt = INT64_MAX;
    if (how == 0 || ((how & 2) && v != line)) return;
    const int64_t at = lineAt + ((how & 1) ? h * 4 + 14 : 10);
    if (at <= now || h > 339) return;
    interruptAt = at;
    if (at < target) { c816.left -= (int)(target - at);target = at; }
}

static int64_t KEEPINRAM(_SoundTime)(int64_t t) { return soundClock + (int64_t)(((uint64_t)(t - soundAt) * soundRatio + soundPart) >> 32); }

static void KEEPINRAM(_RunSound)(int64_t t) { SPCRunTo(_SoundTime(t)); }

uint8_t KEEPINRAM(SPCReadDSP)(uint8_t reg,int64_t time) { SDSPRunTo(time / SDSP_CYCLES);return SDSPRead(reg); }
void KEEPINRAM(SPCWriteDSP)(uint8_t reg,uint8_t data,int64_t time) { SDSPRunTo(time / SDSP_CYCLES);SDSPWrite(reg,data); }

// *******************************************************************************************
//
//                                      Registers
//
// *******************************************************************************************

static void _Latch(int64_t now) { PPULatch((int)(now - lineAt) / 4,line); }

static int KEEPINRAM(_ReadB)(int r,int64_t now) {                                   // 2100 to 21FF
    if (r < 0x40) {
        if (r == 0x37) { if (regs[1] & 0x80) _Latch(now);return -1; }
        return PPURead(r);
    }
    if (r < 0x80) { _RunSound(now);return SPCPortRead(r & 3); }
    if (r == 0x80) { const uint8_t d = work[workAddress];workAddress = (workAddress + 1) & (WORK - 1);return d; }
    return CARRead(0x2100 | r);
}

static void KEEPINRAM(_WriteB)(int r,uint8_t d,int64_t now) {
    if (r < 0x40) { PPUWrite(r,d);return; }
    if (r < 0x80) { _RunSound(now);SPCPortWrite(r & 3,d);return; }
    switch (r) {
        case 0x80: work[workAddress] = d;workAddress = (workAddress + 1) & (WORK - 1);break;
        case 0x81: workAddress = (workAddress & 0x1FF00) | d;break;
        case 0x82: workAddress = (workAddress & 0x100FF) | (d << 8);break;
        case 0x83: workAddress = (workAddress & 0xFFFF) | ((d & 1) << 16);break;
        default: CARWrite(0x2100 | r,d);break;
    }
}

static int KEEPINRAM(_ReadRegister)(int r,int64_t now) {                            // 4200 to 421F
    switch (r) {
        case 0x10: {
            const bool isEarly = now >= blankAt;
            const int v = ((nmiFlag || isEarly) ? 0x80 : 0) | 2;
            if (isEarly) { blankAt = INT64_MAX;isBlankSeen = true; }
            nmiFlag = false;
            return v | 0x100;                                                       // (100 : with 70 from the bus)
        }
        case 0x11: { const int v = timerFlag ? 0x80 : 0;_SetTimer(false);return v | 0x200; }
        case 0x12: {
            const int h = (int)(now - lineAt);
            return (isBlank ? 0x80 : 0) | ((h >= BLANK_FROM || h < BLANK_TO) ? 0x40 : 0) | (now < padsUntil ? 1 : 0) | 0x400;
        }
        case 0x13: return regs[1];
        case 0x14: return quotient & 0xFF;
        case 0x15: return quotient >> 8;
        case 0x16: return product & 0xFF;
        case 0x17: return product >> 8;
        case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
            return (r & 1) ? automatic[(r - 0x18) >> 1] >> 8 : automatic[(r - 0x18) >> 1] & 0xFF;
    }
    return -1;
}

static void KEEPINRAM(_WriteRegister)(C816STATE *c,int r,uint8_t d,int64_t now) {
    const uint8_t was = regs[r];
    regs[r] = d;
    switch (r) {
        case 0x00:
            if ((d & 0x80) && !(was & 0x80) && nmiFlag) { c->nmi = true;C816LookNext(c); } // (So a WAI after this waits for it)
            if (!(d & 0x30)) _SetTimer(false);
            _PlanInterrupt(now);
            break;
        case 0x01: if ((was & 0x80) && !(d & 0x80)) _Latch(now);PADSetOut(d);break;
        case 0x03: product = regs[2] * d;quotient = d;break;
        case 0x06: {
            const uint16_t n = regs[4] | (regs[5] << 8);
            if (d == 0) { quotient = 0xFFFF;product = n; } else { quotient = n / d;product = n % d; }
            break;
        }
        case 0x07: case 0x08: case 0x09: case 0x0A: _PlanInterrupt(now);break;
        case 0x0B: if (d != 0) { dmaChannels = d;dmaIsStarted = false;c->halt = true;C816Look(c); } break;
        case 0x0C: hdmaActive |= d & ~was;break;
        case 0x0D: if ((was ^ d) & 1) MCHSetCost(0x800000,0x1000000,(d & 1) ? QUICK : SLOW);break;
    }
}

/**
 * @brief      The time that a byte takes in the cartridge's memory, in a part of the map, as 420D says.
 */
void MCHSetCost(uint32_t from,uint32_t to,int cost) {
    for (uint32_t a = from;a < to;a += 0x2000) if ((a & 0x400000) || (a & 0x8000)) mchReads[a >> C816_PAGE_BITS].cost = mchWrites[a >> C816_PAGE_BITS].cost = cost;
}

static uint32_t KEEPINRAM(_ReadAt)(C816STATE *c,uint32_t a) {
    const int at = a & 0xFFFF;
    int v = -1;
    if (!(a & 0x400000) && at >= 0x2000 && at < 0x6000) {
        if (at < 0x2200 && at >= 0x2100) { c->left -= QUICK;v = _ReadB(at & 0xFF,NOW(c)); }
        else if (at < 0x4000) { c->left -= QUICK;v = CARRead(a); }
        else if (at < 0x4200) {
            c->left -= SLOWEST;
            if (at == 0x4016 || at == 0x4017) v = (_C816Bus(c,a) & (at == 0x4016 ? 0xFC : 0xE0)) | PADRead(at & 1) | (at == 0x4017 ? 0x1C : 0);
        }
        else if (at < 0x4220) {
            c->left -= QUICK;v = _ReadRegister(at & 31,NOW(c));
            if (v >= 0x100) v = (v & 0xFF) | (_C816Bus(c,a) & ((v & 0x100) ? 0x70 : (v & 0x200) ? 0x7F : 0x3E));
        }
        else if (at >= 0x4300 && at < 0x4380) { c->left -= QUICK;if ((at & 15) < 12 || (at & 15) == 15) v = channels[(at >> 4) & 7][(at & 15) == 15 ? 11 : at & 15]; }
        else { c->left -= QUICK;v = CARRead(a); }
    } else { c->left -= mchReads[a >> C816_PAGE_BITS].cost;v = CARRead(a); }
    return (v < 0) ? _C816Bus(c,a) : (uint32_t)v;
}

static void KEEPINRAM(_WriteAt)(C816STATE *c,uint32_t a,uint8_t d) {
    const int at = a & 0xFFFF;
    if (!(a & 0x400000) && at >= 0x2000 && at < 0x6000) {
        if (at < 0x2200 && at >= 0x2100) { c->left -= QUICK;_WriteB(at & 0xFF,d,NOW(c)); }
        else if (at < 0x4000) { c->left -= QUICK;CARWrite(a,d); }
        else if (at < 0x4200) { c->left -= SLOWEST;if (at == 0x4016) PADStrobe(d & 1); }
        else if (at < 0x4220) { c->left -= QUICK;if (at < 0x4210) _WriteRegister(c,at & 31,d,NOW(c)); }
        else if (at >= 0x4300 && at < 0x4380) { c->left -= QUICK;channels[(at >> 4) & 7][(at & 15) == 15 ? 11 : at & 15] = d;CARWrite(a,d); }
        else { c->left -= QUICK;CARWrite(a,d); }
    } else { c->left -= mchWrites[a >> C816_PAGE_BITS].cost;CARWrite(a,d); }
}

// *******************************************************************************************
//
//                                      DMA
//
// *******************************************************************************************

#define WORD(p)         ((p)[0] | ((p)[1] << 8))
#define SETWORD(p,v)    { const int _v = (v);(p)[0] = _v;(p)[1] = _v >> 8; }

static const uint8_t patterns[8][4] = { { 0,0,0,0 },{ 0,1,0,1 },{ 0,0,0,0 },{ 0,0,1,1 },{ 0,1,2,3 },{ 0,1,0,1 },{ 0,0,0,0 },{ 0,0,1,1 } };
static const uint8_t sizes[8] = { 1,2,2,4,4,4,2,4 };

uint8_t KEEPINRAM(MCHRead)(uint32_t a) {                                            // It can't use 21xx, nor its own registers
    const C816PAGE *p = &mchReads[a >> C816_PAGE_BITS];
    if (p->base != 0) return *(const uint8_t *)(p->base + a);
    const int v = CARRead(a);
    return (v < 0) ? 0 : v;
}

static void KEEPINRAM(_WriteA)(uint32_t a,uint8_t d) {
    const C816PAGE *p = &mchWrites[a >> C816_PAGE_BITS];
    if (p->base != 0) *(uint8_t *)(p->base + a) = d; else if ((a & 0x40FFFF) < 0x2000 || (a & 0x40FFFF) >= 0x6000) CARWrite(a,d);
}

/**
 * @brief      Code in DMA's registers : some unpackers put a block move there, as they are quick, and its banks can be changed.
 */
static int _CodeAt(uint32_t a) {
    const int at = a & 0xFFFF;
    return (!(a & 0x400000) && at >= 0x4300 && at < 0x4380) ? channels[(at >> 4) & 7][(at & 15) == 15 ? 11 : at & 15] : -1;
}

/**
 * @brief      DMA, until it is finished, or there is no time left.
 */
static void KEEPINRAM(_DMA)(void) {
    C816STATE *const c = &c816;
    while (c->left > 0 && dmaChannels != 0) {
        const int n = __builtin_ctz(dmaChannels);
        uint8_t *const r = channels[n];
        if (!dmaIsStarted) { dmaIsStarted = true;dmaIndex = 0;c->left -= 8;CARWrite(0x420B,n); } // (Some chips want to know.)
        const int step = (r[0] & 8) ? 0 : (r[0] & 16) ? -1 : 1,bank = r[4] << 16,to = r[1];
        const uint8_t *const pattern = patterns[r[0] & 7];
        int (*const fetch)(int,uint32_t) = (carChip != NULL) ? carChip->fetch : NULL; // (Some chips change what it reads.)
        int a = WORD(r + 2),count = WORD(r + 5);
        if (count == 0) count = 0x10000;
        if (!(r[0] & 0x80)) {
            const C816PAGE *p = &mchReads[(bank | a) >> C816_PAGE_BITS];
            if (fetch == NULL && (r[0] & 7) == 1 && to == 0x18 && step == 1 && !(dmaIndex & 1) && p->base != 0) { // The usual one : words, to the picture's memory
                int words = count >> 1;
                const int page = (0x2000 - (a & 0x1FFF)) >> 1,time = (c->left + 15) >> 4;
                if (words > page) words = page;
                if (words > time) words = time;
                const uint8_t *from = (const uint8_t *)(p->base + (bank | a));
                if (words > 0) {
                    for (int i = 0;i < words;i++,from += 2) PPUWriteVideo(WORD(from));
                    a = (a + words * 2) & 0xFFFF;count -= words * 2;c->left -= words * 16;
                }
            }
            while (count > 0 && c->left > 0) {
                const int special = (fetch != NULL) ? fetch(n,bank | a) : -1;
                const uint8_t d = (special >= 0) ? special : MCHRead(bank | a);
                c->left -= 8;
                _WriteB((to + pattern[dmaIndex++ & 3]) & 0xFF,d,NOW(c));
                a = (a + step) & 0xFFFF;count--;
                if ((a & 0x1FFF) == 0) break;                                       // (Another page may be quicker.)
            }
        } else while (count > 0 && c->left > 0) {
            const int d = _ReadB((to + pattern[dmaIndex++ & 3]) & 0xFF,NOW(c));
            c->left -= 8;
            _WriteA(bank | a,(d < 0) ? 0 : d);
            a = (a + step) & 0xFFFF;count--;
        }
        SETWORD(r + 2,a);SETWORD(r + 5,count);
        if (count == 0) { dmaChannels &= dmaChannels - 1;dmaIsStarted = false; }
    }
    if (dmaChannels == 0) { c->halt = false;c->wasHalted = true; }
}

/**
 * @brief      HDMA : the next entry of a channel's table.
 */
static void KEEPINRAM(_HDMANext)(int n) {
    uint8_t *const r = channels[n];
    const uint32_t bank = r[4] << 16;
    int at = WORD(r + 8);
    r[10] = MCHRead(bank | at);at = (at + 1) & 0xFFFF;c816.left -= 8;
    if (r[0] & 0x40) {
        r[5] = MCHRead(bank | at);at = (at + 1) & 0xFFFF;
        r[6] = MCHRead(bank | at);at = (at + 1) & 0xFFFF;c816.left -= 16;
    }
    SETWORD(r + 8,at);
    if (r[10] == 0) hdmaActive &= ~(1 << n);
    hdmaMoves |= 1 << n;
}

static void KEEPINRAM(_HDMAStart)(void) {                                           // At the top of the picture
    hdmaActive = regs[12];hdmaMoves = 0;
    if (hdmaActive == 0) return;
    c816.left -= 18;
    for (int n = 0;n < 8;n++) if (regs[12] & (1 << n)) { channels[n][8] = channels[n][2];channels[n][9] = channels[n][3];_HDMANext(n); }
}

static void KEEPINRAM(_HDMA)(void) {                                                // At the end of each line
    const int now = hdmaActive & regs[12];
    if (now == 0) return;
    C816STATE *const c = &c816;
    c->left -= 18;
    for (int n = 0;n < 8;n++) {
        if (!(now & (1 << n))) continue;
        uint8_t *const r = channels[n];
        c->left -= 8;
        if (hdmaMoves & (1 << n)) {
            const bool isIndirect = r[0] & 0x40;
            const uint32_t bank = (isIndirect ? r[7] : r[4]) << 16;
            uint8_t *const where = isIndirect ? r + 5 : r + 8;
            int at = WORD(where);
            const uint8_t *const pattern = patterns[r[0] & 7];
            const int size = sizes[r[0] & 7];
            for (int i = 0;i < size;i++) {
                const int to = (r[1] + pattern[i]) & 0xFF;
                if (r[0] & 0x80) { const int d = _ReadB(to,NOW(c));_WriteA(bank | at,(d < 0) ? 0 : d); } else _WriteB(to,MCHRead(bank | at),NOW(c));
                at = (at + 1) & 0xFFFF;
            }
            c->left -= size * 8;
            SETWORD(where,at);
        }
        r[10]--;
        if (r[10] & 0x80) hdmaMoves |= 1 << n; else hdmaMoves &= ~(1 << n);
        if ((r[10] & 0x7F) == 0) _HDMANext(n);
    }
}

// *******************************************************************************************
//
//                                      Running it
//
// *******************************************************************************************

/**
 * @brief      Run the processor to a time. It may go a little past, and then has less to do the next time.
 */
static void KEEPINRAM(_RunTo)(int64_t t) {
    C816STATE *const c = &c816;
    const int64_t from = target;
    while (target < t) {
        const int64_t next = (interruptAt < t) ? interruptAt : t;
        if (next > target) { c->left += (int)(next - target);target = next; }
        while (c->left > 0) {
            if (dmaChannels != 0) { _DMA();continue; }
            #ifdef CPU_DEBUGGER
            DBGExecute(c);
            if (c->left > 0 && !COMAppRunning()) c->left = 0;
            #else
            MCHExecute(c);
            #endif
        }
        if (target >= interruptAt) { interruptAt = INT64_MAX;_SetTimer(true); }
        if (carChip != NULL && carChip->run != NULL) carChip->run(target);
        if (times > 1 && target >= t && dmaChannels == 0) {                                        // Turbo : more of the same time, that nothing else sees
            const int was = c->left;
            const int64_t before = target;
            c->left = (times - 1) * (int)(target - from);
            c->apart -= c->left;
            while (c->left > 0 && !c->halt) { const int l = c->left;MCHExecute(c);c->apart += l - c->left; }
            c->apart = 0;c->left = was;target = before;
        }
    }
}

/**
 * @brief      Run a frame.
 *
 * @param[in]  draw  Show it
 */
void KEEPINRAM(MCHRunFrame)(bool draw) {
    PADUpdate();
    if (!CARIsIn()) { target += (int64_t)262 * MCH_LINE;lineAt = target;return; }
    const int64_t began = target;
    if (draw) VIDStartFrame();
    int rows = PPURows(),lines = 262;
    int lightX = 0,lightY = -1;
    PADGetLight(&lightX,&lightY);
    for (line = 0;line < lines;line++) {
        lineAt += (line == 0) ? 0 : MCH_LINE;
        if (line == 0) {
            isBlank = nmiFlag = false;field = !field;lines = _Lines();
            PPUStartFrame(field);
            #ifdef CPU_DEBUGGER
            DBGNewFrame();
            #endif
        }
        if (line == rows + 1) {
            isBlank = true;nmiFlag = !isBlankSeen;blankAt = INT64_MAX;PPUSetTime(line,true);PPUStartBlank();
        } else PPUSetTime(line,isBlank || line == 0);
        if (line == rows + 1 && !(regs[0] & 0x80)) isBlankSeen = false;
        blankAt = (line == rows && line != 0) ? lineAt + MCH_LINE : INT64_MAX;
        _PlanInterrupt(lineAt);
        if (line == 0) { _RunTo(lineAt + 20);_HDMAStart(); }
        if (line == rows + 1 && (regs[0] & 0x80)) {                                 // Just after its flag, so a program that waits for that
            _RunTo(lineAt + NMI_AT);                                                // sometimes sees it, and goes on
            if ((nmiFlag || isBlankSeen) && (regs[0] & 0x80)) c816.nmi = true;
            isBlankSeen = false;
        }
        if (line == rows + 1 && (regs[0] & 1)) { _RunTo(lineAt + PADS_AT);PADAutomatic(automatic);padsUntil = lineAt + PADS_AT + PADS_TIME; }
        _RunTo(lineAt + PICTURE_AT);
        if (line == 0) rows = PPURows();
        else if (line <= rows) PPULine(line,draw);
        if (line == lightY + 1 && (regs[1] & 0x80)) PPULatch(lightX + 40,line);
        _RunTo(lineAt + REFRESH_AT);
        c816.left -= REFRESH_TIME;
        _RunTo(lineAt + HDMA_AT);
        if (line <= rows) _HDMA();
        _RunTo(lineAt + MCH_LINE);
        _RunSound(target);
        if (line % SOUND_LINES == SOUND_LINES - 1) SDSPRunTo(spc.now / SDSP_CYCLES);
    }
    lineAt += MCH_LINE;line = 0;
    const uint64_t passed = (uint64_t)(target - soundAt) * soundRatio + soundPart;  // (So that these numbers don't get too big)
    soundAt = target;soundClock += passed >> 32;soundPart = passed & 0xFFFFFFFF;
    MCHGetStatistics()->cycles += target - began;
    VIDEndFrame();
}

// *******************************************************************************************
//
//                                      Turbo
//
// *******************************************************************************************

void MCHSetTurbo(int on) { turbo = on != 0;times = 1; }
int MCHGetTurbo(void) { return turbo; }

void MCHAdjustTurbo(int taken,int most) {
    if (!turbo) return;
    if (taken > most && times > 1) times--;
    else if (times < MOST_TIMES && taken * (times + 2) / (times + 1) < most) times++;
}

// *******************************************************************************************
//
//                                      Starting it
//
// *******************************************************************************************

uint8_t *MCHWork(void) { return work; }
uint8_t MCHGetRegister(int r) { return (r < 0x20) ? regs[r] : channels[(r >> 4) & 7][r & 15]; }

/**
 * @brief      The memory map : its own memory, and the cartridge's.
 */
static void _Map(void) {
    for (int i = 0;i < 2048;i++) { mchReads[i] = mchWrites[i] = (C816PAGE){ 0,SLOW }; }
    CARMap();
    for (int bank = 0;bank < 256;bank++) {
        if (bank & 0x40) continue;
        const int page = bank * 8;
        mchReads[page] = mchWrites[page] = (C816PAGE){ (uintptr_t)work - (bank << 16),SLOW };
        for (int i = 1;i < 3;i++) mchReads[page + i].base = mchWrites[page + i].base = 0;
    }
    for (int i = 0;i < 16;i++) mchReads[0x7E * 8 + i] = mchWrites[0x7E * 8 + i] = (C816PAGE){ (uintptr_t)work - 0x7E0000,SLOW };
    for (int i = 0;i < 8;i++) {                                                     // Past the end is the start again.
        mchReads[2048 + i] = mchReads[i];mchWrites[2048 + i] = mchWrites[i];
        if (mchReads[i].base != 0) mchReads[2048 + i].base -= 0x1000000;
        if (mchWrites[i].base != 0) mchWrites[2048 + i].base -= 0x1000000;
    }
}

#ifdef CPU_DEBUGGER
/**
 * @brief      The debugger's lines : names and values, with a tab between each. Lines 1 to 3 have half the room.
 */
static void _Describe(int n,char *buffer) {
    switch (n) {
        case 0: sprintf(buffer,"LN\t%d\tHC\t%d",line,(int)(NOW(&c816) - lineAt) / 4);break;
        case 1: sprintf(buffer,"MD\t%d%s",PPUPeek(5) & 7,(PPUPeek(5) & 8) ? "+" : "");break;
        case 2: sprintf(buffer,"BRT\t%02X",PPUPeek(0));break;
        case 3: sprintf(buffer,"INT\t%02X",regs[0]);break;
        case 4: sprintf(buffer,"SCR\t%02X %02X\tMA\t%02X",PPUPeek(0x2C),PPUPeek(0x2D),PPUPeek(0x31));break;
        case 5: sprintf(buffer,"DMA\t%02X\tHD\t%02X",dmaChannels,regs[12]);break;
        case 6: sprintf(buffer,"SPC\t%04X\tIO\t%02X",spc.pc,SPCPortRead(0));break;
    }
}
#endif

#ifdef CPU_DEBUGGER
static uint8_t _VideoByte(uint32_t a) { return ((const uint8_t *)PPUVideo())[a & 0xFFFF]; }
static uint8_t _ColourByte(uint32_t a) { return ((const uint8_t *)PPUColours())[a & 0x1FF]; }
static uint8_t _ObjectByte(uint32_t a) { return (a < 544) ? PPUObjects()[a] : 0; }
static uint8_t _SoundByte(uint32_t a) { return SPCPeek(a); }
static uint8_t _VoiceByte(uint32_t a) { return SDSPPeek(a & 0x7F); }
static const DBGMEMORY memories[] = {                                               // The debugger's F3
    { "VIDEO",_VideoByte,0x10000 },{ "COLOURS",_ColourByte,0x200 },{ "OBJECTS",_ObjectByte,544 },{ "SOUND",_SoundByte,0x10000 },{ "VOICES",_VoiceByte,0x80 }
};
static void _SyncSound(void) { _RunSound(NOW(&c816)); }
#endif

/**
 * @brief      The memory that should be in the board's internal RAM. main() asks for it before it starts anything else, as what the display, SD
 *             card, USB and network take leaves no piece that is big enough.
 */
bool MCHTakeMemory(void) {
    if (work == NULL) work = COMFastMemory(WORK);
    return PPUTakeMemory() && work != NULL;
}

bool MCHInitialise(void) {
    if (!MCHTakeMemory() || !SPCInitialise() || !PPUInitialise() || !VIDInitialise()) return false;
    memset(work,0x55,WORK);
    SDSPInitialise(spcMemory);
    #ifdef CPU_DEBUGGER
    DBGSetMachine(MCHPeek,_Describe,MCHReset,MCHNow);DBGSetCPU(MCHExecute,MCHStep);
    DBGSetMemories(memories,sizeof(memories) / sizeof(memories[0]));DBGSetSound(_SyncSound);
    #endif
    return true;
}

static void _Start(void) {
    memset(regs,0,sizeof(regs));regs[1] = 0xFF;PADSetOut(0xFF);
    dmaChannels = hdmaActive = hdmaMoves = 0;nmiFlag = timerFlag = isBlankSeen = false;blankAt = interruptAt = INT64_MAX;
    quotient = product = 0;workAddress = 0;padsUntil = 0;isBlank = false;
    memset(automatic,0,sizeof(automatic));
    soundRatio = ((uint64_t)SOUND_CLOCK << 32) / (MCHIsPAL() ? MCH_CLOCK_PAL : MCH_CLOCK_NTSC);
    _Map();CARReset();PADReset();
    PPUReset(MCHIsPAL());
    SPCReset();SDSPReset();
    C816ResetState(&c816,CARIsIn() ? MCHRead(0xFFFC) | (MCHRead(0xFFFD) << 8) : 0);
    lineAt = target;
    #ifdef CPU_DEBUGGER
    DBGAfterReset();
    #endif
    VIDRedraw();
}

void MCHReset(void) {
    memset(work,0x55,WORK);memset(channels,0xFF,sizeof(channels));memset(spcMemory,0,0x10000);
    c816.a = c816.x = c816.y = 0;
    _Start();
}

void MCHPressReset(void) { _Start(); }

// *******************************************************************************************
//
//                                      Looking at it
//
// *******************************************************************************************

uint8_t MCHPeek(uint32_t a) {
    a &= 0xFFFFFF;
    const C816PAGE *p = &mchReads[a >> C816_PAGE_BITS];
    if (p->base != 0) return *(const uint8_t *)(p->base + a);
    const int at = a & 0xFFFF;
    if (at >= 0x2100 && at < 0x2140) return PPUPeek(at & 63);
    if (at >= 0x2140 && at < 0x2180) return SPCPortRead(at & 3);
    if (at >= 0x4200 && at < 0x4210) return regs[at & 31];
    if (at >= 0x4218 && at < 0x4220) return _ReadRegister(at & 31,0);
    if (at >= 0x4300 && at < 0x4380) return channels[(at >> 4) & 7][at & 15];
    return 0;
}

void MCHPoke(uint32_t a,uint8_t d) {
    a &= 0xFFFFFF;
    const C816PAGE *p = &mchWrites[a >> C816_PAGE_BITS];
    const int left = c816.left,kept = c816.kept;
    if (p->base != 0) { *(uint8_t *)(p->base + a) = d;return; }
    const C816PAGE *rom = &mchReads[a >> C816_PAGE_BITS];
    if (rom->base != 0) { *(uint8_t *)(rom->base + a) = d;return; }                 // A cartridge can be changed like this
    _WriteAt(&c816,a,d);
    c816.left = left;c816.kept = kept;
}
