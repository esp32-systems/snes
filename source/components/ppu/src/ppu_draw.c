// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      ppu_draw.c
//      Purpose :   The two picture chips : drawing
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      It is sent words (PPUDo), which are changes to its own copy of the memories and registers, and lines to draw.
//
//      How a line is made :
//          1. Each background that is shown is fetched, once : lists of its 8 pixel pieces that aren't empty, one for each priority.
//             A piece's pixels are 4 bits each in a word, which is quick to make from the planes, with a table for each byte.
//          2. The objects are put in a line of their own. Which are on which line is worked out when they have changed.
//          3. The main screen is painted from the back to the front, and the sub screen if it is wanted, in the parts that the
//             windows leave. A pixel is its colour : 15 bits, and the top one for "this can have colour maths".
//          4. The two are put together.
//      The main and sub screens have 8 pixels more at each end, so that pieces needn't be cut there.
//

#include <string.h>
#include <stdlib.h>
#include "ppu_module.h"
#ifndef RUNTIME
#include "esp_heap_caps.h"
#endif

#define KB              (1024)
#define EDGE            (8)
#define WIDTH           (PPU_WIDTH)
#define MATHS           (0x8000)                                                    // On the sub screen : there is something there
#define LAYERS          (6)                                                         // 4 backgrounds, the objects, and the maths, for windows
#define OBJECT_LAYER    (4)
#define MATHS_LAYER     (5)
#define MOST_OBJECTS    (32)                                                        // On a line,
#define MOST_PIECES     (34)                                                        // and pieces of them
#define HOT             __attribute__((hot))

typedef struct { int16_t x;uint16_t palette;uint32_t low,high; } PIECE;             // high : the other 4 bits, with 256 colours
typedef struct { int16_t from,to;bool inside; } PART;                               // Of a line, for a window

static uint16_t *video;                                                             // 32K words
static uint8_t objects[544];
static uint16_t *colours;                                                           // The palette, and again with MATHS set
static uint16_t *direct;                                                            // The same for direct colour, for each of the 8 palettes
static uint8_t regs[64];
static int across[4],down[4];                                                       // Scrolling
static int matrix[4],centreX,centreY,scrollX,scrollY;                               // Mode 7's
static uint8_t scrollOld,scrollOld2,mode7Old;
static int fixedColour,hidden = 0;
static PPUROW row;

static uint32_t *spread;                                                            // A byte's bits, in 8 lots of 4 : and the other way round
static PIECE (*pieces)[2][MOST_PIECES];                                             // By background, and priority. 4 to 7 : the sub screen's, if it has its own
static int counts[8][2];
static struct { bool is;uint16_t colour[WIDTH];uint8_t level[WIDTH]; } *blocky;     // A background as pixels, for mosaics. The level is 0 for nothing
static uint8_t mode7[WIDTH];

static uint16_t *objectLine;                                                        // The priority + 1, and a colour's number
static int objectFrom,objectTo,objectPriorities;
static uint8_t (*onLine)[MOST_OBJECTS];
static uint8_t onLineCount[PPU_ROWS + 1];
static bool objectsChanged = true;

static PART parts[LAYERS][6];
static int partCount[LAYERS];
static bool windowsChanged = true;
static uint16_t *mainScreen,*subScreen,*made;

// *******************************************************************************************
//
//                                      Starting
//
// *******************************************************************************************

static void *_Slow(uint32_t size) {
    #ifdef RUNTIME
    return malloc(size);
    #else
    return heap_caps_malloc(size,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    #endif
}

/**
 * @brief      Its 64K. On the board that is best in the internal RAM, so this is asked for before anything else is started : from the PSRAM, a
 *             line took three times as long. The others are small, and used again for each line, so the cache keeps them.
 */
bool PPUTakeMemory(void) {
    if (video == NULL) video = COMFastMemory(64 * KB);
    return video != NULL;
}

bool PPUDrawInitialise(void) {
    PPUTakeMemory();
    colours = COMFastMemory(512 * 2);spread = COMFastMemory(512 * 4);
    objectLine = COMFastMemory((WIDTH + EDGE * 2) * 2);mainScreen = COMFastMemory((WIDTH + EDGE * 2) * 2);
    subScreen = COMFastMemory((WIDTH + EDGE * 2) * 2);made = COMFastMemory(WIDTH * 2 * 2);
    pieces = _Slow(sizeof(PIECE) * 8 * 2 * MOST_PIECES);
    onLine = _Slow(sizeof(onLine[0]) * PPU_ROWS);direct = _Slow(8 * 512 * 2);blocky = _Slow(sizeof(*blocky) * 4);
    if (video == NULL || colours == NULL || direct == NULL || spread == NULL || pieces == NULL || blocky == NULL || onLine == NULL ||
        objectLine == NULL || mainScreen == NULL || subScreen == NULL || made == NULL) return false;
    memset(blocky,0,sizeof(*blocky) * 4);memset(objectLine,0,(WIDTH + EDGE * 2) * 2);
    for (int i = 0;i < 256;i++) {
        spread[i] = spread[256 + i] = 0;
        for (int b = 0;b < 8;b++) if (i & (0x80 >> b)) { spread[i] |= 1 << (b * 4);spread[256 + i] |= 1 << ((7 - b) * 4); }
        for (int p = 0;p < 8;p++) {
            const int c = ((i & 7) << 2) | ((p & 1) << 1) | (((i >> 3) & 7) << 7) | (((p >> 1) & 1) << 6) | ((i >> 6) << 13) | ((p >> 2) << 12);
            direct[p * 512 + i] = c;direct[p * 512 + 256 + i] = c | MATHS;
        }
    }
    return true;
}

static void _Reset(void) {
    memset(video,0,64 * KB);memset(objects,0,sizeof(objects));memset(regs,0,sizeof(regs));regs[0] = 0x80;
    for (int i = 0;i < 256;i++) { colours[i] = 0;colours[256 + i] = MATHS; }
    memset(across,0,sizeof(across));memset(down,0,sizeof(down));memset(matrix,0,sizeof(matrix));
    centreX = centreY = scrollX = scrollY = 0;scrollOld = scrollOld2 = mode7Old = 0;fixedColour = 0;
    objectsChanged = windowsChanged = true;
}

void PPUHide(int layers) { hidden = layers; }

// *******************************************************************************************
//
//                                      The backgrounds
//
// *******************************************************************************************

static inline __attribute__((always_inline)) uint32_t _Planes(int at,const uint32_t *s) { // Two of them
    const uint32_t w = video[at & 0x7FFF];
    return s[w & 0xFF] | (s[w >> 8] << 1);
}

/**
 * @brief      Put a piece in its background's list, if there is anything in it.
 */
static inline __attribute__((always_inline)) void _Piece(int list,int bits,int x,int entry,int tile,int line,int tiles,int palettes) {
    const uint32_t *s = spread + ((entry & 0x4000) ? 256 : 0);
    const int at = tiles + tile * bits * 4 + line;
    uint32_t low = _Planes(at,s),high = 0;
    if (bits >= 4) low |= _Planes(at + 8,s) << 2;
    if (bits == 8) { high = _Planes(at + 16,s) | (_Planes(at + 24,s) << 2); }
    if ((low | high) == 0) return;
    const int priority = (entry >> 13) & 1;
    PIECE *p = &pieces[list][priority][counts[list][priority]++];
    p->x = x;p->low = low;p->high = high;
    const int palette = (entry >> 10) & 7;
    p->palette = (bits == 2) ? palettes + palette * 4 : (bits == 4) ? palette * 16 : palette;
}

static inline int _MapRow(int bg,int tileY) {
    const int map = regs[7 + bg];
    return ((map & 0xFC) << 8) + (tileY & 31) * 32 + (((map & 2) && (tileY & 32)) ? ((map & 1) ? 0x800 : 0x400) : 0);
}

#define TILES(bg)       (((regs[0x0B + ((bg) >> 1)] >> (((bg) & 1) * 4)) & 15) << 12)
#define IS_LARGE(bg)    (regs[5] & (0x10 << (bg)))

static inline __attribute__((always_inline)) void _FetchBits(int bg,int bits,int y,int palettes) {
    const int shift = IS_LARGE(bg) ? 4 : 3,x = across[bg],tiles = TILES(bg);
    const int map = _MapRow(bg,y >> shift),wide = (regs[7 + bg] & 1) ? 0x400 : 0;
    int column = x >> 3;
    for (int i = 0,at = -(x & 7);i < 33;i++,at += 8,column++) {
        const int tileX = column >> (shift - 3);
        const int entry = video[(map + (tileX & 31) + ((tileX & 32) ? wide : 0)) & 0x7FFF];
        int tile = entry & 0x3FF,line = y & 7;
        if (entry & 0x8000) line ^= 7;
        if (shift == 4) {
            if ((column ^ (entry >> 14)) & 1) tile++;
            if (((y >> 3) ^ (entry >> 15)) & 1) tile += 16;
            tile &= 0x3FF;
        }
        _Piece(bg,bits,at,entry,tile,line,tiles,palettes);
    }
}

static void HOT KEEPINRAM(_Fetch2)(int bg,int y,int palettes) { _FetchBits(bg,2,y,palettes); }
static void HOT KEEPINRAM(_Fetch4)(int bg,int y) { _FetchBits(bg,4,y,0); }
static void HOT KEEPINRAM(_Fetch8)(int bg,int y) { _FetchBits(bg,8,y,0); }

/**
 * @brief      Modes 2, 4 and 6 : the third background is how far each column of the others is moved.
 */
static void _FetchMoved(int bg,int bits,int y,int mode) {
    const int shift = IS_LARGE(bg) ? 4 : 3,tiles = TILES(bg),applies = 0x2000 << bg;
    const int wide = (regs[7 + bg] & 1) ? 0x400 : 0,wide3 = (regs[9] & 1) ? 0x400 : 0,shift3 = IS_LARGE(2) ? 4 : 3;
    const int rowX = _MapRow(2,down[2] >> shift3),rowY = _MapRow(2,(down[2] + 8) >> shift3);
    for (int i = 0;i < 33;i++) {
        int x = across[bg],yy = y + down[bg];
        if (i != 0) {
            const int c = ((across[2] >> 3) + i - 1) >> (shift3 - 3),of = (c & 31) + ((c & 32) ? wide3 : 0);
            const int first = video[(rowX + of) & 0x7FFF];
            if (mode == 4) {
                if (first & applies) { if (first & 0x8000) yy = y + (first & 0x3FF); else x = (first & 0x3F8) | (x & 7); }
            } else {
                const int second = video[(rowY + of) & 0x7FFF];
                if (first & applies) x = (first & 0x3F8) | (x & 7);
                if (second & applies) yy = y + (second & 0x3FF);
            }
        }
        const int column = (x >> 3) + i,tileX = column >> (shift - 3);
        const int entry = video[(_MapRow(bg,yy >> shift) + (tileX & 31) + ((tileX & 32) ? wide : 0)) & 0x7FFF];
        int tile = entry & 0x3FF,line = yy & 7;
        if (entry & 0x8000) line ^= 7;
        if (shift == 4) {
            if ((column ^ (entry >> 14)) & 1) tile++;
            if (((yy >> 3) ^ (entry >> 15)) & 1) tile += 16;
            tile &= 0x3FF;
        }
        const int at = i * 8 - (across[bg] & 7);
        if (bits == 2) _Piece(bg,2,at,entry,tile,line,tiles,0); else if (bits == 4) _Piece(bg,4,at,entry,tile,line,tiles,0); else _Piece(bg,8,at,entry,tile,line,tiles,0);
    }
}

/**
 * @brief      Every other of 16 pixels.
 */
static uint32_t _Half(uint32_t left,uint32_t right,int odd) {
    uint32_t r = 0;
    for (int i = 0;i < 4;i++) r |= (((left >> ((i * 2 + odd) * 4)) & 15) << (i * 4)) | (((right >> ((i * 2 + odd) * 4)) & 15) << (i * 4 + 16));
    return r;
}

/**
 * @brief      Modes 5 and 6, of 512 pixels : the main screen has the odd ones, and the sub screen the even. A tile is always 16 across.
 */
static void _FetchFine(int bg,int bits,int y,bool isMoved) {
    const int shift = IS_LARGE(bg) ? 4 : 3,tiles = TILES(bg),wide = (regs[7 + bg] & 1) ? 0x400 : 0;
    for (int i = 0;i < 33;i++) {
        int x = across[bg],yy = y + down[bg];
        if (isMoved && i != 0) {
            const int c = (across[2] >> 3) + i - 1,of = (c & 31) + (((c & 32) && (regs[9] & 1)) ? 0x400 : 0);
            const int first = video[(_MapRow(2,down[2] >> 3) + of) & 0x7FFF],second = video[(_MapRow(2,(down[2] + 8) >> 3) + of) & 0x7FFF];
            if (first & 0x2000) x = (first & 0x3F8) | (x & 7);
            if (second & 0x2000) yy = y + (second & 0x3FF);
        }
        const int column = (x >> 3) + i;
        const int entry = video[(_MapRow(bg,yy >> shift) + (column & 31) + ((column & 32) ? wide : 0)) & 0x7FFF];
        int tile = entry & 0x3FF,line = yy & 7;
        if (entry & 0x8000) line ^= 7;
        if (shift == 4 && (((yy >> 3) ^ (entry >> 15)) & 1)) tile += 16;
        const uint32_t *s = spread + ((entry & 0x4000) ? 256 : 0);
        uint32_t halves[2];
        for (int h = 0;h < 2;h++) {
            const int at = tiles + ((tile + h) & 0x3FF) * bits * 4 + line;
            halves[h] = _Planes(at,s);
            if (bits == 4) halves[h] |= _Planes(at + 8,s) << 2;
        }
        if (entry & 0x4000) { const uint32_t t = halves[0];halves[0] = halves[1];halves[1] = t; }
        const int priority = (entry >> 13) & 1,palette = ((entry >> 10) & 7) * (bits == 2 ? 4 : 16);
        for (int odd = 0;odd < 2;odd++) {
            const uint32_t low = _Half(halves[0],halves[1],odd);
            const int list = odd ? bg : bg + 4;
            if (low != 0) pieces[list][priority][counts[list][priority]++] = (PIECE){ i * 8 - (across[bg] & 7),palette,low,0 };
        }
    }
}

/**
 * @brief      Mode 7 : one background of 1024 x 1024, turned and stretched.
 */
static void HOT KEEPINRAM(_FetchMode7)(int y) {
    #define SIGNED13(v) ((int)((uint32_t)(v) << 19) >> 19)
    #define CLIP(v)     (((v) & 0x2000) ? ((v) | ~0x3FF) : ((v) & 0x3FF))
    const int select = regs[0x1A];
    const int cx = SIGNED13(centreX),cy = SIGNED13(centreY),ox = CLIP(SIGNED13(scrollX) - cx),oy = CLIP(SIGNED13(scrollY) - cy);
    if (select & 2) y = 255 - y;
    int a = matrix[0],c = matrix[2];
    int u = ((a * ox) & ~63) + ((matrix[1] * oy) & ~63) + ((matrix[1] * y) & ~63) + (cx << 8);
    int v = ((c * ox) & ~63) + ((matrix[3] * oy) & ~63) + ((matrix[3] * y) & ~63) + (cy << 8);
    if (select & 1) { u += a * 255;v += c * 255;a = -a;c = -c; }
    const uint8_t *const m = (const uint8_t *)video;
    const int over = select >> 6;
    if (over < 2) {
        for (int x = 0;x < WIDTH;x++,u += a,v += c) {
            const int tile = m[((v >> 11) & 127) * 256 + ((u >> 11) & 127) * 2];
            mode7[x] = m[tile * 128 + ((v >> 8) & 7) * 16 + ((u >> 8) & 7) * 2 + 1];
        }
    } else for (int x = 0;x < WIDTH;x++,u += a,v += c) {
        int tile = 0;
        if (((u | v) & ~0x3FFFF) == 0) tile = m[((v >> 11) & 127) * 256 + ((u >> 11) & 127) * 2];
        else if (over == 2) { mode7[x] = 0;continue; }
        mode7[x] = m[tile * 128 + ((v >> 8) & 7) * 16 + ((u >> 8) & 7) * 2 + 1];
    }
}

/**
 * @brief      A mosaic : a background as pixels, each one of the first in its block.
 */
static void _ToBlocks(int bg,int size,bool isDirect) {
    memset(blocky[bg].level,0,WIDTH);
    blocky[bg].is = true;
    for (int priority = 0;priority < 2;priority++) {
        for (int i = 0;i < counts[bg][priority];i++) {
            const PIECE *p = &pieces[bg][priority][i];
            for (int b = 0;b < 8;b++) {
                const int x = p->x + b,n = ((p->low >> (b * 4)) & 15) | (((p->high >> (b * 4)) & 15) << 4);
                if (n == 0 || x < 0 || x >= WIDTH) continue;
                blocky[bg].colour[x] = isDirect ? direct[p->palette * 512 + n] : colours[(p->high ? 0 : p->palette) + n];
                blocky[bg].level[x] = priority + 1;
            }
        }
    }
    for (int x = 0;x < WIDTH;x++) {
        const int from = x - x % size;
        blocky[bg].colour[x] = blocky[bg].colour[from];blocky[bg].level[x] = blocky[bg].level[from];
    }
}

// *******************************************************************************************
//
//                                      The objects
//
// *******************************************************************************************

static const uint8_t objectWide[8][2] = { { 8,16 },{ 8,32 },{ 8,64 },{ 16,32 },{ 16,64 },{ 32,64 },{ 16,32 },{ 16,32 } };
static const uint8_t objectHigh[8][2] = { { 8,16 },{ 8,32 },{ 8,64 },{ 16,32 },{ 16,64 },{ 32,64 },{ 32,64 },{ 32,32 } };

/**
 * @brief      Which objects are on which lines : the first 32 of each, the front one first.
 */
static void HOT __attribute__((noinline)) _SortObjects(void) {
    objectsChanged = false;
    memset(onLineCount,0,sizeof(onLineCount));
    const int first = (regs[3] & 0x80) ? regs[2] >> 1 : 0,size = regs[1] >> 5,half = (regs[0x33] >> 1) & 1;
    for (int k = 0;k < 128;k++) {
        const int i = (first + k) & 127;
        const uint8_t *o = objects + i * 4;
        const int more = objects[0x200 + (i >> 2)] >> ((i & 3) * 2),large = (more >> 1) & 1;
        if ((more & 1) && o[0] != 0 && o[0] + objectWide[size][large] <= 256) continue; // Off the left. (At 256 it isn't seen, but is counted.)
        const int high = objectHigh[size][large] >> half;
        for (int r = 0;r < high;r++) {
            const int line = (o[1] + r) & 0xFF;
            if (line < PPU_ROWS && onLineCount[line] < MOST_OBJECTS) onLine[line][onLineCount[line]++] = i;
        }
    }
}

static void HOT KEEPINRAM(_Objects)(int line) {
    if (objectsChanged) _SortObjects();
    if (objectTo > objectFrom) memset(objectLine + EDGE + objectFrom,0,(objectTo - objectFrom) * 2);
    objectFrom = WIDTH;objectTo = 0;objectPriorities = 0;
    const int size = regs[1] >> 5,names = (regs[1] & 7) << 13,gap = (((regs[1] >> 3) & 3) + 1) << 12;
    int left = MOST_PIECES;
    for (int n = onLineCount[line] - 1;n >= 0;n--) {                                // The one in front is put on last. If there are too many
        const int i = onLine[line][n];                                              // pieces, it is the front ones that are lost.
        const uint8_t *o = objects + i * 4;
        const int more = objects[0x200 + (i >> 2)] >> ((i & 3) * 2),large = (more >> 1) & 1,kind = o[3];
        const int wide = objectWide[size][large] >> 3,high = objectHigh[size][large];
        int r = (line - o[1]) & 0xFF,x = o[0] - ((more & 1) << 8);
        if (regs[0x33] & 2) r = r * 2 + (row.field ? 1 : 0);
        if (kind & 0x80) r = (objectWide[size][large] == high) ? high - 1 - r : (r ^ ((high >> 1) - 1));
        const uint32_t *s = spread + ((kind & 0x40) ? 256 : 0);
        const int tiles = names + ((kind & 1) ? gap : 0) + ((((o[2] >> 4) + (r >> 3)) & 15) << 8) + (r & 7);
        const uint32_t colour = (((kind >> 4) & 3) + 1) << 8 | 0x80 | ((kind & 0x0E) << 3);
        for (int c = 0;c < wide;c++,x += 8) {
            if (x <= -8 || x >= WIDTH) continue;
            if (left-- == 0) return;
            const int tile = (o[2] + ((kind & 0x40) ? wide - 1 - c : c)) & 15,at = tiles + tile * 16;
            uint32_t p = _Planes(at,s) | (_Planes(at + 8,s) << 2);
            if (p == 0) continue;
            objectPriorities |= 1 << ((kind >> 4) & 3);
            if (x < objectFrom) objectFrom = x;
            if (x + 8 > objectTo) objectTo = x + 8;
            for (uint16_t *to = objectLine + EDGE + x;p != 0;p >>= 4,to++) if (p & 15) *to = colour | (p & 15);
        }
    }
}

// *******************************************************************************************
//
//                                      The windows
//
// *******************************************************************************************

/**
 * @brief      Divide the line into the parts that are inside each layer's window, and those that aren't.
 */
static void __attribute__((noinline)) _Windows(void) {
    windowsChanged = false;
    int edges[6],count = 0;
    edges[count++] = 0;edges[count++] = WIDTH;
    for (int w = 0;w < 2;w++) {
        const int l = regs[0x26 + w * 2],r = regs[0x27 + w * 2];
        if (l <= r) { edges[count++] = l;edges[count++] = r + 1; }
    }
    for (int i = 1;i < count;i++) for (int j = i;j > 0 && edges[j] < edges[j - 1];j--) { const int t = edges[j];edges[j] = edges[j - 1];edges[j - 1] = t; }
    for (int layer = 0;layer < LAYERS;layer++) {
        const int select = regs[0x23 + (layer >> 1)] >> ((layer & 1) * 4),logic = (regs[0x2A + (layer >> 2)] >> ((layer & 3) * 2)) & 3;
        int n = 0;
        PART *p = parts[layer];
        for (int i = 0;i + 1 < count;i++) {
            const int x = edges[i],to = edges[i + 1];
            if (x == to) continue;
            const bool one = (x >= regs[0x26] && x <= regs[0x27]) != (select & 1),two = (x >= regs[0x28] && x <= regs[0x29]) != ((select >> 2) & 1);
            bool inside = false;
            if ((select & 10) == 10) inside = (logic == 0) ? (one || two) : (logic == 1) ? (one && two) : (logic == 2) ? (one != two) : (one == two);
            else if (select & 2) inside = one;
            else if (select & 8) inside = two;
            if (n != 0 && p[n - 1].inside == inside) p[n - 1].to = to; else p[n++] = (PART){ x,to,inside };
        }
        partCount[layer] = n;
    }
}

// *******************************************************************************************
//
//                                      Painting
//
// *******************************************************************************************

/**
 * @brief      Paint a list of pieces, between two places.
 */
static void HOT KEEPINRAM(_PaintPieces)(uint16_t *to,const PIECE *p,int count,int from,int end,const uint16_t *palette) {
    for (;count > 0;count--,p++) {
        int x = p->x;
        uint32_t low = p->low;
        if (x < from) { if (x + 8 <= from) continue;if (from != 0) low &= 0xFFFFFFFFu << ((from - x) * 4); }
        if (x + 8 > end) { if (x >= end) break;if (end != WIDTH) low &= 0xFFFFFFFFu >> ((x + 8 - end) * 4); }
        uint16_t *d = to + x;
        const uint16_t *c = palette + p->palette;
        uint32_t n;
        if ((n = low & 15) != 0) d[0] = c[n];
        if ((n = (low >> 4) & 15) != 0) d[1] = c[n];
        if ((n = (low >> 8) & 15) != 0) d[2] = c[n];
        if ((n = (low >> 12) & 15) != 0) d[3] = c[n];
        if ((n = (low >> 16) & 15) != 0) d[4] = c[n];
        if ((n = (low >> 20) & 15) != 0) d[5] = c[n];
        if ((n = (low >> 24) & 15) != 0) d[6] = c[n];
        if ((n = low >> 28) != 0) d[7] = c[n];
    }
}

static void HOT KEEPINRAM(_PaintDeep)(uint16_t *to,const PIECE *p,int count,int from,int end,const uint16_t *palette,bool isDirect) {
    for (;count > 0;count--,p++) {
        const int x = p->x;
        if (x + 8 <= from) continue;
        if (x >= end) break;
        const uint16_t *c = palette + (isDirect ? p->palette * 512 : 0);
        uint32_t low = p->low,high = p->high;
        for (int i = (x < from) ? from - x : 0,last = (x + 8 > end) ? end - x : 8;i < last;i++) {
            const uint32_t n = ((low >> (i * 4)) & 15) | (((high >> (i * 4)) & 15) << 4);
            if (n != 0) to[x + i] = c[n];
        }
    }
}

/**
 * @brief      One layer, at one priority.
 *
 * @param[in]  what   In the order of the tables below
 * @param[in]  flag   MATHS, or 0
 */
static void HOT KEEPINRAM(_Layer)(uint16_t *to,int what,int mode,bool isSub,int flag,int from,int end) {
    const int bg = what >> 1,priority = what & 1;
    if (what >= 8) {
        const int wanted = (what - 7) << 8;
        if (from < objectFrom) from = objectFrom;
        if (end > objectTo) end = objectTo;
        const uint16_t *c = colours + ((isSub && flag) ? 256 : 0);
        const uint16_t *d = objectLine + EDGE;
        for (int x = from;x < end;x++) {
            const int v = d[x];
            if ((v & 0xF00) == wanted) to[x] = c[v & 0xFF] | ((v & 0x40) ? flag : 0); // Only the last four palettes can have maths.
        }
        return;
    }
    const bool isDirect = (regs[0x30] & 1) && bg == 0 && (mode == 3 || mode == 4 || mode == 7);
    const uint16_t *palette = (isDirect ? direct : colours) + (flag ? 256 : 0);
    if (mode == 7) {
        if (bg == 0) { for (int x = from;x < end;x++) if (mode7[x] != 0) to[x] = palette[mode7[x]]; }
        else for (int x = from;x < end;x++) { const int n = mode7[x] & 0x7F;if (n != 0 && (mode7[x] >> 7) == priority) to[x] = palette[n]; }
        return;
    }
    if (blocky[bg].is) {
        for (int x = from;x < end;x++) if (blocky[bg].level[x] == priority + 1) to[x] = blocky[bg].colour[x] | flag;
        return;
    }
    const int list = (isSub && (mode == 5 || mode == 6)) ? bg + 4 : bg;
    if (bg == 0 && (mode == 3 || mode == 4)) _PaintDeep(to,pieces[list][priority],counts[list][priority],from,end,palette,isDirect);
    else _PaintPieces(to,pieces[list][priority],counts[list][priority],from,end,palette);
}

//
//      The layers, from the back to the front : a background's number x 2 + its priority, or 8 + an object's. Mode 1 has two orders.
//
static const int8_t orders[][13] = {
    { 6,4,8,7,5,9,2,0,10,3,1,11,-1 },{ 4,8,5,9,2,0,10,3,1,11,-1 },{ 2,8,0,9,3,10,1,11,-1 },{ 2,8,0,9,3,10,1,11,-1 },
    { 2,8,0,9,3,10,1,11,-1 },{ 2,8,0,9,3,10,1,11,-1 },{ 8,0,9,10,1,11,-1 },{ 2,8,0,9,3,10,11,-1 },{ 4,8,9,2,0,10,3,1,11,5,-1 }
};

/**
 * @brief      Paint a screen.
 *
 * @param[in]  layers   A bit for each, of those that there are
 * @param[in]  masked   Those that aren't shown inside their windows
 * @param[in]  maths    Those that have colour maths, or on the sub screen all of them, to show that something is there
 */
static void HOT KEEPINRAM(_Screen)(uint16_t *to,int mode,bool isSub,int layers,int masked,int maths) {
    for (const int8_t *o = orders[(mode == 1 && (regs[5] & 8)) ? 8 : mode];*o >= 0;o++) {
        const int layer = (*o >= 8) ? OBJECT_LAYER : *o >> 1;
        if (!(layers & (1 << layer))) continue;
        if (layer == OBJECT_LAYER) { if (!(objectPriorities & (1 << (*o - 8)))) continue; }
        else if (mode != 7 && !blocky[layer].is && counts[(isSub && (mode == 5 || mode == 6)) ? layer + 4 : layer][*o & 1] == 0) continue;
        const int flag = (maths & (1 << layer)) ? MATHS : 0;
        if (!(masked & (1 << layer))) { _Layer(to,*o,mode,isSub,flag,0,WIDTH);continue; }
        for (int i = 0;i < partCount[layer];i++) if (!parts[layer][i].inside) _Layer(to,*o,mode,isSub,flag,parts[layer][i].from,parts[layer][i].to);
    }
}

// *******************************************************************************************
//
//                                      Putting the screens together
//
// *******************************************************************************************

/**
 * @brief      Two colours, added or subtracted, all three parts at once. What has carried from a part into the next is found, taken
 *             out, and made into that part being full (or empty).
 */
static inline __attribute__((always_inline)) uint32_t _Sum(uint32_t a,uint32_t b,bool isLess,bool isHalf) {
    if (!isLess) {
        const uint32_t s = a + b;
        if (isHalf) return (s - ((a ^ b) & 0x0421)) >> 1;
        const uint32_t c = (s - ((a ^ b) & 0x0421)) & 0x8420;
        return ((s - c) | (c - (c >> 5))) & 0x7FFF;
    }
    const uint32_t d = a - b + 0x8420,c = (d - ((a ^ b) & 0x8420)) & 0x8420,r = (d - c) & (c - (c >> 5));
    return isHalf ? (r >> 1) & 0x3DEF : r;
}

static inline __attribute__((always_inline)) void _MathsLoop(uint16_t *to,const uint16_t *m,const uint16_t *s,int from,int end,bool isLess,bool isHalf,bool isBlack) {
    const uint32_t fixed = fixedColour;
    for (int x = from;x < end;x++) {
        const uint32_t a = m[x];
        if (!(a & MATHS)) { to[x] = isBlack ? 0 : a;continue; }
        const uint32_t b = (s != NULL) ? s[x] : fixed;
        to[x] = _Sum(isBlack ? 0 : a & 0x7FFF,b & 0x7FFF,isLess,isHalf && !isBlack && (s == NULL || (b & MATHS)));
    }
}

static void HOT KEEPINRAM(_AddPlain)(uint16_t *to,const uint16_t *m,const uint16_t *s,int from,int end) { _MathsLoop(to,m,s,from,end,false,false,false); }
static void HOT KEEPINRAM(_AddHalf)(uint16_t *to,const uint16_t *m,const uint16_t *s,int from,int end) { _MathsLoop(to,m,s,from,end,false,true,false); }
static void HOT _LessPlain(uint16_t *to,const uint16_t *m,const uint16_t *s,int from,int end) { _MathsLoop(to,m,s,from,end,true,false,false); }
static void _LessHalf(uint16_t *to,const uint16_t *m,const uint16_t *s,int from,int end) { _MathsLoop(to,m,s,from,end,true,true,false); }

/**
 * @brief      A part of the line, with colour maths, or black, or neither.
 */
static void HOT KEEPINRAM(_Join)(uint16_t *to,const uint16_t *m,const uint16_t *s,int from,int end,bool isBlack,bool isMaths) {
    const int how = regs[0x31] >> 6;
    if (!isMaths) {
        if (isBlack) memset(to + from,0,(end - from) * 2);
        else {
            int x = from;
            if (x & 1) { to[x] = m[x] & 0x7FFF;x++; }
            for (;x + 1 < end;x += 2) *(uint32_t *)(to + x) = *(const uint32_t *)(m + x) & 0x7FFF7FFF; // (They are all on words)
            if (x < end) to[x] = m[x] & 0x7FFF;
        }
    }
    else if (isBlack) _MathsLoop(to,m,s,from,end,how & 2,false,true);
    else if (how == 0) _AddPlain(to,m,s,from,end);
    else if (how == 1) _AddHalf(to,m,s,from,end);
    else if (how == 2) _LessPlain(to,m,s,from,end);
    else _LessHalf(to,m,s,from,end);
}

static void HOT KEEPINRAM(_Line)(int line) {
    row.row = line - 1;row.width = WIDTH;row.brightness = regs[0] & 15;
    if ((regs[0] & 0x80) || row.brightness == 0) { memset(made,0,WIDTH * 2);row.brightness = 15;PPUOutput(&row,made);return; }
    if (windowsChanged) _Windows();
    const int mode = regs[5] & 7;
    static const uint8_t there[8] = { 0x1F,0x17,0x13,0x13,0x13,0x13,0x11,0x11 };
    const int present = (there[mode] | ((mode == 7 && (regs[0x33] & 0x40)) ? 2 : 0)) & ~hidden;
    const int onMain = regs[0x2C] & present;
    const bool isFine = mode == 5 || mode == 6 || (regs[0x33] & 8);
    //
    //      Is there any maths, and is it with the sub screen ? Adding a fixed colour of black does nothing, and is common.
    //
    const int when = (regs[0x30] >> 4) & 3;
    bool isMaths = when != 3 && (regs[0x31] & 0x3F & (onMain | 0x20)) != 0;
    const bool withSub = regs[0x30] & 2;
    if (isMaths && !withSub && fixedColour == 0 && !(regs[0x31] & 0x40)) isMaths = false;
    const int onSub = ((isMaths && withSub) || isFine) ? regs[0x2D] & present : 0;
    if (isMaths && withSub && onSub == 0 && fixedColour == 0) isMaths = false;      // (There is nothing there, so it isn't halved.)
    const int used = onMain | onSub;

    const int size = (regs[6] >> 4) + 1,blocks = (size > 1) ? regs[6] & 15 : 0;
    memset(counts,0,sizeof(counts));
    for (int bg = 0;bg < 4;bg++) {
        blocky[bg].is = false;
        if (!(used & (1 << bg)) || mode == 7) continue;
        const int y = (blocks & (1 << bg)) ? line - (line - 1) % size : line;
        const int bits = (mode == 0) ? 2 : (bg == 0) ? ((mode == 3 || mode == 4) ? 8 : 4) : (bg == 1) ? ((mode == 4 || mode == 5) ? 2 : 4) : 2;
        if (mode == 5 || mode == 6) _FetchFine(bg,bits,row.interlaced ? y * 2 + (row.field ? 1 : 0) : y,mode == 6);
        else if (mode == 2 || mode == 4) _FetchMoved(bg,bits,y,mode);
        else if (bits == 2) _Fetch2(bg,y + down[bg],(mode == 0) ? bg * 32 : 0);
        else if (bits == 4) _Fetch4(bg,y + down[bg]);
        else _Fetch8(bg,y + down[bg]);
        if ((blocks & (1 << bg)) && mode != 5 && mode != 6) _ToBlocks(bg,size,(regs[0x30] & 1) && bits == 8);
    }
    if (mode == 7 && (used & 3)) {
        _FetchMode7((blocks & 1) ? line - (line - 1) % size : line);
        if (blocks & 1) for (int x = 0;x < WIDTH;x++) mode7[x] = mode7[x - x % size];
    }
    if (used & 0x10) _Objects(line - 1);

    uint16_t *const m = mainScreen + EDGE,*const s = subScreen + EDGE;
    const int maths = isMaths ? regs[0x31] : 0;
    const uint32_t back = colours[(maths & 0x20) ? 256 : 0];
    for (int i = 0;i < WIDTH / 2;i++) ((uint32_t *)m)[i] = back | (back << 16);
    _Screen(m,mode,false,onMain,regs[0x2E],maths);
    if (onSub != 0 || isFine) {
        const uint32_t under = isFine ? (withSub ? colours[0] : back) : (uint32_t)fixedColour;
        for (int i = 0;i < WIDTH / 2;i++) ((uint32_t *)s)[i] = under | (under << 16);
        _Screen(s,mode,true,onSub,regs[0x2F],(isFine && !withSub) ? maths : 0x3F);
    }

    const int black = regs[0x30] >> 6;
    uint16_t *const to = isFine ? s + 0 : made;                                     // (Not used, if fine)
    const uint16_t *with = (withSub && onSub != 0) ? s : NULL;
    static uint16_t joined[2][WIDTH] __attribute__((aligned(4)));
    uint16_t *const mainMade = isFine ? joined[0] : to;
    const bool wasHalf = regs[0x31] & 0x40;
    if (withSub && onSub == 0 && wasHalf) regs[0x31] &= ~0x40;                      // Only the fixed colour is there, and it isn't the one that is halved with.
    if (when == 0 || when == 3) if (black == 0 || black == 3) {
        _Join(mainMade,m,with,0,WIDTH,black == 3,isMaths);
        if (isFine) _Join(joined[1],s,NULL,0,WIDTH,black == 3,isMaths && !withSub);
        goto joinedAll;
    }
    for (int i = 0;i < partCount[MATHS_LAYER];i++) {
        const PART *p = &parts[MATHS_LAYER][i];
        const bool isBlack = black == 3 || (black == 1 && !p->inside) || (black == 2 && p->inside);
        const bool here = isMaths && (when == 0 || (when == 1 && p->inside) || (when == 2 && !p->inside));
        _Join(mainMade,m,with,p->from,p->to,isBlack,here);
        if (isFine) _Join(joined[1],s,NULL,p->from,p->to,isBlack,here && !withSub);
    }
joinedAll:
    if (wasHalf) regs[0x31] |= 0x40;
    if (isFine) {
        for (int x = 0;x < WIDTH;x++) { made[x * 2] = joined[1][x];made[x * 2 + 1] = joined[0][x]; }
        row.width = WIDTH * 2;
    }
    PPUOutput(&row,made);
}

// *******************************************************************************************
//
//                                      What it is sent
//
// *******************************************************************************************

static void KEEPINRAM(_Register)(int r,int d) {
    regs[r] = d;
    switch (r) {
        case 0x01: case 0x02: case 0x03: objectsChanged = true;break;
        case 0x0D: scrollX = mode7Old | (d << 8);mode7Old = d;
            // fall through
        case 0x0F: case 0x11: case 0x13:
            across[(r - 0x0D) >> 1] = ((d << 8) | (scrollOld & ~7) | (scrollOld2 & 7)) & 0x3FF;scrollOld = scrollOld2 = d;break;
        case 0x0E: scrollY = mode7Old | (d << 8);mode7Old = d;
            // fall through
        case 0x10: case 0x12: case 0x14: down[(r - 0x0E) >> 1] = ((d << 8) | scrollOld) & 0x3FF;scrollOld = d;break;
        case 0x1B: case 0x1C: case 0x1D: case 0x1E: matrix[r - 0x1B] = (int16_t)(mode7Old | (d << 8));mode7Old = d;break;
        case 0x1F: centreX = mode7Old | (d << 8);mode7Old = d;break;
        case 0x20: centreY = mode7Old | (d << 8);mode7Old = d;break;
        case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28: case 0x29: case 0x2A: case 0x2B: windowsChanged = true;break;
        case 0x32:
            if (d & 0x20) fixedColour = (fixedColour & ~0x1F) | (d & 31);
            if (d & 0x40) fixedColour = (fixedColour & ~0x3E0) | ((d & 31) << 5);
            if (d & 0x80) fixedColour = (fixedColour & ~0x7C00) | ((d & 31) << 10);
            break;
        case 0x33: objectsChanged = true;break;
    }
}

void HOT KEEPINRAM(PPUDo)(uint32_t w) {
    if (w & 0x80000000) { video[(w >> 16) & 0x7FFF] = w;return; }
    const int at = (w >> 16) & 0xFFF,d = w & 0xFFFF;
    switch (w >> 28) {
        case PPU_REGISTER: _Register(at,d);break;
        case PPU_COLOUR: colours[at] = d;colours[256 + at] = d | MATHS;break;
        case PPU_OBJECT:
            if (objects[at * 2] == (d & 0xFF) && objects[at * 2 + 1] == d >> 8) break;
            objects[at * 2] = d;objects[at * 2 + 1] = d >> 8;objectsChanged = true;
            break;
        case PPU_LINE: _Line(d);break;
        case PPU_FRAME: row.rows = (at & 4) ? 239 : 224;row.field = at & 2;row.interlaced = at & 1;break;
        case PPU_END: break;
        case PPU_RESET: _Reset();break;
    }
}
