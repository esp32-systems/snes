// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_video.c
//      Purpose :   The picture, on the display
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      What the picture chips' ports are sent goes in a queue of words, for the other half of them (ppu_draw.c). On the board that is
//      done by the worker, on core 1, which also makes the display's lines. The PC does it at once. A line that is the same as it was
//      isn't put on the display again.
//
//      Its 256 x 224 are shown 3 x 3, as 768 x 672, or 896 across, which is nearly as wide as they were on a television. With 512
//      across, two of them are three of the display's. When it is interlaced, the two fields have different lines of the three.
//

#include <string.h>
#include <stdlib.h>
#include "common_module.h"
#include "display_module.h"
#include "ppu_module.h"
#include "snes_module.h"

#define SCALE           (3)
#define SQUARE          (PPU_WIDTH * SCALE)
#define WIDE            (PPU_WIDTH * 7 / 2)
#define CLEAR_ROWS      (8)

typedef struct { uint32_t is[2];uint8_t width,brightness,shape,isIn; } SEEN;
static SEEN *seen;                                                                  // What is on the display, for each line of each field
static volatile bool redraw = true;                                                 // The next frame, all of it
static volatile int shape = 0;
static uint32_t *low,*high;                                                         // A colour's low 8 bits, and its high 7, as the display has them, to be added
static int tablesFor = -1;

typedef uint32_t __attribute__((aligned(1),may_alias)) ANY32;                       // At any address

/**
 * @brief      The colours at a brightness. A part's 5 bits are v x 255 / 31, and green's are in both tables.
 */
static void _MakeTables(int brightness) {
    tablesFor = brightness;
    #define PART(v) ((uint32_t)((v) * 255.0f / 31.0f * (brightness + 1) / 16.0f + 0.5f))
    for (int i = 0;i < 256;i++) low[i] = (PART(i & 31) << 16) + (PART(i >> 5) << 8);
    for (int i = 0;i < 128;i++) high[i] = PART(i >> 2) + (PART((i & 3) << 3) << 8);
}

#define COLOUR(c)       (low[(c) & 0xFF] + high[(c) >> 8])
#define MIXED(a,b)      (((a) & (b)) + ((((a) ^ (b)) & 0xFEFEFE) >> 1))
#define PUT(c)          { *(ANY32 *)p = (c);p += 3; }

/**
 * @brief      4 pixels, 3 across : 9 words.
 */
static inline uint32_t *_Three(uint32_t *to,uint32_t a,uint32_t b,uint32_t c,uint32_t d) {
    to[0] = a | (a << 24);to[1] = (a >> 8) | (a << 16);to[2] = (a >> 16) | (b << 8);to[3] = (b >> 24) | b | (b << 24);
    to[4] = (b >> 8) | (c << 16);to[5] = (c >> 16) | (c << 8);to[6] = c | (d << 24);to[7] = (d >> 8) | (d << 16);
    to[8] = (d >> 16) | (d << 8);
    return to + 9;
}

static void _Clear(void) {
    for (int y = 0;y < DSP_HEIGHT;y += CLEAR_ROWS) {
        uint8_t *b = DSPRowBuffer();
        memset(b,0,DSP_STRIDE);
        DSPRowOutput(b,0,DSP_STRIDE,y,CLEAR_ROWS);
    }
    memset(seen,0,sizeof(SEEN) * PPU_ROWS * 2);
}

/**
 * @brief      Two numbers for a line's colours, to know if it is the same again. The colours themselves would be 230K for a frame, which
 *             pushed everything else out of the board's cache.
 */
static inline __attribute__((always_inline)) void _Number(uint32_t *is,const uint16_t *colours,int width) {
    const uint32_t *c = (const uint32_t *)colours;
    uint32_t a = 0x9E3779B1,b = 0x85EBCA77;
    for (int i = 0;i < width / 2;i += 2) {
        a = (a ^ c[i]) * 0x01000193;b = (b + c[i + 1]) * 0x9E3779B1;
        a ^= b >> 15;b ^= a >> 13;
    }
    is[0] = a;is[1] = b;
}

void KEEPINRAM(PPUOutput)(const PPUROW *r,const uint16_t *c) {
    static int rows = 0;
    if (r->row == 0) { if (redraw || r->rows != rows) { redraw = false;rows = r->rows;_Clear(); } }
    if (r->row >= rows) return;
    SEEN *s = &seen[r->row * 2 + ((r->interlaced && r->field) ? 1 : 0)];
    const int isFine = r->width == PPU_WIDTH * 2,isWide = shape;
    uint32_t is[2];
    _Number(is,c,r->width);
    if (s->isIn && s->width == isFine && s->brightness == r->brightness && s->shape == isWide && s->is[0] == is[0] && s->is[1] == is[1]) return;
    s->isIn = 1;s->width = isFine;s->brightness = r->brightness;s->shape = isWide;s->is[0] = is[0];s->is[1] = is[1];
    if (tablesFor != r->brightness) _MakeTables(r->brightness);
    const int size = isWide ? WIDE : SQUARE,left = (DSP_WIDTH - size) / 2;
    uint8_t *buffer = DSPRowBuffer(),*p = buffer + left * DSP_BYTES_PER_PIXEL;
    if (!isFine && !isWide) {
        uint32_t *to = (uint32_t *)p;                                               // (It starts on a word.)
        for (int x = 0;x < PPU_WIDTH;x += 4) to = _Three(to,COLOUR(c[x]),COLOUR(c[x + 1]),COLOUR(c[x + 2]),COLOUR(c[x + 3]));
    } else if (!isFine) {
        for (int x = 0;x < PPU_WIDTH;x += 2) {
            const uint32_t a = COLOUR(c[x]),b = COLOUR(c[x + 1]);
            PUT(a);PUT(a);PUT(a);PUT(MIXED(a,b));PUT(b);PUT(b);PUT(b);
        }
    } else if (!isWide) {
        for (int x = 0;x < PPU_WIDTH * 2;x += 2) { const uint32_t a = COLOUR(c[x]),b = COLOUR(c[x + 1]);PUT(a);PUT(MIXED(a,b));PUT(b); }
    } else for (int x = 0;x < PPU_WIDTH * 2;x += 4) {
        const uint32_t a = COLOUR(c[x]),b = COLOUR(c[x + 1]),d = COLOUR(c[x + 2]),e = COLOUR(c[x + 3]);
        PUT(a);PUT(a);PUT(b);PUT(MIXED(b,d));PUT(d);PUT(e);PUT(e);
    }
    const int y = (DSP_HEIGHT - rows * SCALE) / 2 + r->row * SCALE;
    if (!r->interlaced) DSPRowOutput(buffer,left * DSP_BYTES_PER_PIXEL,size * DSP_BYTES_PER_PIXEL,y,SCALE);
    else if (r->field) DSPRowOutput(buffer,left * DSP_BYTES_PER_PIXEL,size * DSP_BYTES_PER_PIXEL,y + 2,1);
    else DSPRowOutput(buffer,left * DSP_BYTES_PER_PIXEL,size * DSP_BYTES_PER_PIXEL,y,2);
}

// *******************************************************************************************
//
//                                          The queue
//
// *******************************************************************************************

#define WORDS           (8192)                                                      // A power of 2
#define WAKE_WORDS      (1024)                                                      // Waking the worker costs more than queueing.
#define WAKE_LINES      (8)

static uint32_t *words;
static uint32_t added = 0,taken = 0,wokenAt = 0;                                    // Ever
static uint32_t linesAsked = 0,linesDrawn = 0;                                      // Ever
static bool hasWorker = false;

#define GET(v)      __atomic_load_n(&(v),__ATOMIC_ACQUIRE)
#define SET(v,n)    __atomic_store_n(&(v),n,__ATOMIC_RELEASE)

static void KEEPINRAM(_Work)(void) {
    uint32_t t = taken;
    while (true) {
        const uint32_t to = GET(added);
        if (t == to) return;
        while (t != to) {
            const uint32_t w = words[t % WORDS];
            PPUDo(w);t++;
            if ((w >> 28) == PPU_LINE) SET(linesDrawn,linesDrawn + 1);
            if ((t & 63) == 0 || (w >> 28) == PPU_LINE) SET(taken,t);
        }
        SET(taken,t);
    }
}

static void KEEPINRAM(_Wake)(void) { wokenAt = added;COMWakeWorker(); }

void KEEPINRAM(PPUSend)(uint32_t w) {
    if (!hasWorker) { PPUDo(w);return; }
    if (added - GET(taken) >= WORDS) { _Wake();while (added - GET(taken) >= WORDS) { } }
    words[added % WORDS] = w;
    SET(added,added + 1);
    const uint32_t kind = w >> 28;
    if (kind == PPU_LINE) linesAsked++;
    if (kind == PPU_END || (kind == PPU_LINE && (w % WAKE_LINES) == 0) || added - wokenAt >= WAKE_WORDS) _Wake();
}

/**
 * @brief      Can there be another picture ? The last lines of the one before may still be to do, as they will be before they are wanted. If they
 *             couldn't, one that took a little too long would lose the whole of the next.
 */
#define LINES_LATE      (96)
bool KEEPINRAM(VIDReady)(void) { return !hasWorker || linesAsked - GET(linesDrawn) <= LINES_LATE; }

/**
 * @brief      Wait until everything queued is drawn, as the frame buffer is wanted.
 */
void VIDFlush(void) {
    if (!hasWorker) return;
    _Wake();COMFinishWorker();
}

void VIDStartFrame(void) { }

/**
 * @brief      What was written after the picture is given to the worker now. Left in the queue, the next frame would think that this one was
 *             still being drawn, and be missed out.
 */
void VIDEndFrame(void) { if (hasWorker && GET(taken) != added) _Wake(); }

void VIDRedraw(void) { redraw = true; }
void VIDSetShape(int s) { shape = (s != 0);redraw = true; }
int VIDGetShape(void) { return shape; }

bool VIDInitialise(void) {
    seen = calloc(PPU_ROWS * 2,sizeof(SEEN));
    low = COMFastMemory(256 * 4);high = COMFastMemory(128 * 4);words = COMFastMemory(WORDS * 4);
    if (seen == NULL || low == NULL || high == NULL || words == NULL) return false;
    hasWorker = COMStartWorker(_Work);
    #ifndef RUNTIME
    DSPSetWait(VIDFlush);
    #endif
    return true;
}
