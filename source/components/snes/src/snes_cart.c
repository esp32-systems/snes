// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      snes_cart.c
//      Purpose :   The cartridge : its file, what it is, where its memory goes, and what its battery keeps
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      A file is the ROM, perhaps with 512 bytes before it from a copier. What is in it is found from the ROM's own header, which
//      is in one of three places. Each is given points for being likely.
//
//      What the battery keeps is in /software/snes/saves, by the cartridge's name. It is looked at about once a second. If it has changed, and
//      then has stayed the same for a second, it is written, a piece each frame.
//

#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <ctype.h>
#include "common_module.h"
#include "storage_module.h"
#include "archive_module.h"
#include "snes_module.h"
#ifndef RUNTIME
#include "esp_heap_caps.h"
#endif

#define KB              (1024)
#define MB              (1024 * KB)
#define BIGGEST         (12 * MB)
#define SAVES           "/software/snes/saves"
#define LOOK_FRAMES     (64)
#define SAVE_PIECE      (4096)
#define QUICK           (6)
#define SLOW            (8)

CARTRIDGE cart;
const CARCHIP *carChip = NULL;
static char where[FS_MAXFILENAMESIZE + 1] = "";
static char problem[80] = "";
static uint8_t *saved = NULL;                                                       // What the file has
static int region = 0,frames = 0;
static bool isChanged = false;
static int32_t saving = -1;                                                         // The file, while it is being written
static uint32_t savingAt = 0;

static const char *const chipNames[] = { "","DSP-1","DSP-2","DSP-3","DSP-4","Super FX","OBC1","SA-1","S-DD1","S-RTC","SPC7110","ST010/ST011","ST018","CX4","a chip that isn't known" };
static const CARCHIP *const chips[] = { NULL,&dsp1Chip,&dsp2Chip,NULL,NULL,&gsuChip,&obc1Chip,&sa1Chip,&sdd1Chip,NULL,NULL,NULL,NULL,&cx4Chip,NULL };

uint8_t *CARAllocate(uint32_t size) {
    #ifdef RUNTIME
    return calloc(1,size);
    #else
    return heap_caps_calloc(1,size,MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    #endif
}

bool CARIsIn(void) { return cart.rom != NULL; }
const char *CARWhere(void) { return where; }
const char *CARProblem(void) { return problem; }
void CARSetRegion(int r) { region = r; }
int CARGetRegion(void) { return region; }

const char *CARDescribe(void) {
    static char text[120];
    static const char *const maps[] = { "LoROM","HiROM","ExHiROM","ExLoROM","SA-1","S-DD1","SPC7110","Super FX" };
    if (!CARIsIn()) return "";
    snprintf(text,sizeof(text),"%s : %uK, %s%s%s%s",cart.title,(unsigned)(cart.romSize / KB),maps[cart.map],cart.isPAL ? ", PAL" : "",cart.chip != 0 ? ", " : "",chipNames[cart.chip]);
    return text;
}

// *******************************************************************************************
//
//                                      What is it ?
//
// *******************************************************************************************

/**
 * @brief      How likely it is that a header is here.
 */
static int _Points(const uint8_t *rom,uint32_t size,uint32_t at,int kind) {
    if (at + 0x40 > size) return -100;
    const uint8_t *h = rom + at;                                                    // From FFC0
    const int map = h[0x15] & 0x2F,start = h[0x3C] | (h[0x3D] << 8);
    int points = 0;
    if (((h[0x1C] | (h[0x1D] << 8)) ^ (h[0x1E] | (h[0x1F] << 8))) == 0xFFFF) points += 8;
    if (kind == 0 && (map == 0x20 || map == 0x22 || map == 0x23)) points += 3;
    if (kind == 1 && (map == 0x21 || map == 0x2A)) points += 3;
    if (kind == 2 && map == 0x25) points += 5;
    if (h[0x1A] == 0x33) points += 2;                                               // The longer header
    if (h[0x17] >= 7 && h[0x17] <= 13) points++;
    if (h[0x18] <= 8) points++;
    if (h[0x19] <= 20) points++;
    int letters = 0;
    for (int i = 0;i < 21;i++) if (h[i] >= 0x20 && h[i] < 0x7F) letters++;
    if (letters >= 18) points += 2;
    if (start < 0x8000) return points - 20;
    const uint32_t code = (kind == 0) ? start - 0x8000 : (at & ~0xFFFF) + start;    // What it starts with is usually one of these.
    const uint8_t op = (code < size) ? rom[code] : 0;
    if (op == 0x78 || op == 0x18 || op == 0x38 || op == 0x9C || op == 0x4C || op == 0x5C) points += 8;
    else if (op == 0xC2 || op == 0xE2 || op == 0xAD || op == 0xAE || op == 0xAC || op == 0xAF || op == 0xA9 || op == 0xA2 || op == 0xA0 || op == 0x20 || op == 0x22) points += 4;
    else if (op == 0x00 || op == 0x02 || op == 0xDB || op == 0x42 || op == 0xFF) points -= 8;
    else points -= 6;
    return points;
}

static void _FindOut(void) {
    static const uint32_t places[3] = { 0x7FC0,0xFFC0,0x40FFC0 };
    int best = 0,most = -1000;
    for (int i = 0;i < 3;i++) {
        const int p = _Points(cart.rom,cart.romSize,places[i],i);
        if (p > most) { most = p;best = i; }
    }
    static uint8_t none[0x50];
    const uint8_t *h = (places[best] + 0x40 <= cart.romSize) ? cart.rom + places[best] : none + 16;
    cart.map = (best == 0) ? CAR_LOROM : (best == 1) ? CAR_HIROM : CAR_EXHIROM;
    if (best == 0 && cart.romSize > 4 * MB) cart.map = CAR_EXLOROM;
    for (int i = 0;i < 21;i++) cart.title[i] = (h[i] >= 0x20 && h[i] < 0x7F) ? h[i] : ' ';
    cart.title[21] = '\0';
    for (int i = 20;i >= 0 && cart.title[i] == ' ';i--) cart.title[i] = '\0';
    cart.ramSize = (h[0x18] == 0 || h[0x18] > 8) ? 0 : KB << h[0x18];
    cart.isPAL = h[0x19] >= 2 && h[0x19] <= 12;
    const int kind = h[0x16],low = kind & 15,high = kind >> 4;
    cart.hasBattery = low == 2 || low == 5 || low == 6 || low == 9 || low == 10;
    cart.chip = CHIP_NONE;
    if (low >= 3) switch (high) {
        case 0:
            cart.chip = CHIP_DSP1;
            if (strncmp(cart.title,"DUNGEON MASTER",14) == 0) cart.chip = CHIP_DSP2;
            if (strncmp(cart.title,"SD\xB6\xDE\xDD",5) == 0 || strncmp((const char *)h,"SD\xB6\xDE\xDD",5) == 0) cart.chip = CHIP_DSP3;
            if (strncmp(cart.title,"TOP GEAR 3000",13) == 0 || strncmp(cart.title,"PLANETS CHAMP TG3000",20) == 0) cart.chip = CHIP_DSP4;
            break;
        case 1: cart.chip = CHIP_GSU;cart.map = CAR_GSUROM;break;
        case 2: cart.chip = CHIP_OBC1;break;
        case 3: cart.chip = CHIP_SA1;cart.map = CAR_SA1ROM;break;
        case 4: cart.chip = CHIP_SDD1;cart.map = CAR_SDD1ROM;break;
        case 5: cart.chip = CHIP_SRTC;break;
        case 15: {
            const int more = (h[0x1A] == 0x33) ? h[-1] : 0;
            cart.chip = (more == 0 && (h[0x15] & 15) != 10) ? CHIP_ST010 : (more == 0) ? CHIP_SPC7110 : (more == 1) ? CHIP_ST010 : (more == 2) ? CHIP_ST018 : (more == 0x10) ? CHIP_CX4 : CHIP_UNKNOWN;
            if (cart.chip == CHIP_SPC7110) cart.map = CAR_SPC7110ROM;
            break;
        }
        default: cart.chip = CHIP_UNKNOWN;break;
    }
    if (cart.chip == CHIP_GSU) { cart.ramSize = (h[0x1A] == 0x33 && h[-3] != 0 && h[-3] < 8) ? KB << h[-3] : 32 * KB; }
    if (cart.chip == CHIP_OBC1 || cart.chip == CHIP_SPC7110) { if (cart.ramSize == 0) cart.ramSize = 8 * KB;cart.hasBattery = true; }
    cart.hasClock = cart.chip == CHIP_SRTC || (cart.chip == CHIP_SPC7110 && low == 9);
    cart.isFast = h[0x15] & 0x10;
}

// *******************************************************************************************
//
//                                      Its file
//
// *******************************************************************************************

static bool _Ends(const char *name,const char *end) {
    const int n = strlen(name),e = strlen(end);
    return n > e && strcasecmp(name + n - e,end) == 0;
}

static bool _IsROM(const char *name) { return _Ends(name,".sfc") || _Ends(name,".smc") || _Ends(name,".fig") || _Ends(name,".swc"); }
bool CARIsCartridge(const char *name) { return _IsROM(name) || _Ends(name,".zip"); }
static bool _Wanted(const char *name,uint32_t size) { return _IsROM(name) && size >= 32 * KB && size <= BIGGEST + 512; }

static void _SaveName(char *name,const char *end) {
    const char *from = strrchr(where,'/');
    from = (from == NULL) ? where : from + 1;
    const char *dot = strrchr(from,'.');
    const int length = (dot == NULL) ? (int)strlen(from) : (int)(dot - from);
    snprintf(name,FS_MAXFILENAMESIZE + 1,SAVES "/%.*s%s",(length > 100) ? 100 : length,from,end);
}

static void _LoadSave(void) {
    char name[FS_MAXFILENAMESIZE + 1];
    _SaveName(name,".srm");
    const int32_t h = FSOpenMode(name,FSMODE_READ);
    if (h >= 0) { FSRead(h,cart.ram,cart.ramSize);FSClose(h); }
    memcpy(saved,cart.ram,cart.ramSize);
}

static void _Remove(void) {
    CARSave();
    if (saving >= 0) { FSClose(saving);saving = -1; }
    free(cart.rom);free(cart.ram);free(saved);
    memset(&cart,0,sizeof(cart));saved = NULL;carChip = NULL;where[0] = problem[0] = '\0';isChanged = false;
}

bool CARInsertData(const char *name,uint8_t *data,uint32_t size) {
    uint32_t packed = size;
    if (size > 4 && memcmp(data,"PK\3\4",4) == 0) {
        ARCENTRY e;
        uint8_t *out = ARCFind(data,size,0,_Wanted,&e) ? ARCExtract(data,size,&e) : NULL;
        free(data);
        if (out == NULL) return false;
        data = out;size = e.size;
    }
    const uint32_t before = ((size & (KB - 1)) == 512) ? 512 : 0;
    if (size < 32 * KB || size > BIGGEST + 512) { free(data);return false; }
    (void)packed;
    _Remove();
    if (before != 0) memmove(data,data + before,size - before);
    cart.rom = data;cart.romSize = size - before;
    strncpy(where,name,sizeof(where) - 1);
    _FindOut();
    carChip = chips[cart.chip];
    if (cart.chip != CHIP_NONE && carChip == NULL) snprintf(problem,sizeof(problem),"It has %s%s in it, which isn't here",(cart.chip == CHIP_UNKNOWN) ? "" : "a ",chipNames[cart.chip]);
    if (cart.ramSize != 0) {
        cart.ram = CARAllocate(cart.ramSize + 4);saved = CARAllocate(cart.ramSize);
        if (cart.ram == NULL || saved == NULL) { _Remove();return false; }
        memset(cart.ram,0xFF,cart.ramSize);
        if (cart.hasBattery) _LoadSave(); else memset(cart.ram,0,cart.ramSize);
    }
    LOG("Cartridge : %s",(char *)CARDescribe());
    if (problem[0] != '\0') LOG("%s",problem);
    return true;
}

bool CARInsert(const char *name) {
    if (name[0] == '\0') { _Remove();return true; }
    char path[FS_MAXFILENAMESIZE + 1];
    strncpy(path,name,sizeof(path) - 1);path[sizeof(path) - 1] = '\0';
    const int32_t h = FSOpenMode(path,FSMODE_READ);
    if (h < 0) return false;
    const int32_t size = FSSize(h);
    uint8_t *data = (size > 0 && size <= BIGGEST + 512) ? malloc(size) : NULL;
    if (data == NULL) { FSClose(h);return false; }
    int32_t got = 0;
    while (got < size) {                                                            // In pieces, so that the light flashes
        const int32_t piece = (size - got > 64 * KB) ? 64 * KB : size - got;
        STGLoading();
        if (FSRead(h,data + got,piece) != piece) break;
        got += piece;
    }
    FSClose(h);
    if (got != size) { free(data);return false; }
    return CARInsertData(path,data,size);
}

// *******************************************************************************************
//
//                                      Its battery
//
// *******************************************************************************************

static void _SavePiece(void) {
    uint32_t size = cart.ramSize - savingAt;
    if (size > SAVE_PIECE) size = SAVE_PIECE;
    const bool isRight = FSWrite(saving,saved + savingAt,size) == (int32_t)size;
    savingAt += size;
    if (savingAt < cart.ramSize && isRight) return;
    if (FSClose(saving) < 0 || !isRight) LOG("The battery's memory couldn't be saved");
    saving = -1;
}

static bool _StartSaving(void) {
    char name[FS_MAXFILENAMESIZE + 1];
    memcpy(saved,cart.ram,cart.ramSize);isChanged = false;
    FSCreateDirectory("/software"),FSCreateDirectory("/software/snes");FSCreateDirectory(SAVES);
    _SaveName(name,".srm");
    saving = FSOpenMode(name,FSMODE_WRITE | FSMODE_CREATE);savingAt = 0;
    if (saving < 0) LOG("The battery's memory couldn't be saved");
    return saving >= 0;
}

void CARUpdate(void) {
    if (saving >= 0) { _SavePiece();return; }
    if (cart.ram == NULL || !cart.hasBattery || ++frames % LOOK_FRAMES != 0) return;
    static uint32_t before = 0;
    uint32_t sum = 0;
    for (uint32_t i = 0;i < cart.ramSize;i += 4) sum = (sum ^ *(const uint32_t *)(cart.ram + i)) * 16777619u;
    const bool isStill = sum == before;
    before = sum;
    if (memcmp(cart.ram,saved,cart.ramSize) == 0) { isChanged = false;return; }
    if (isChanged && isStill) _StartSaving();
    isChanged = true;
}

void CARSave(void) {
    while (saving >= 0) _SavePiece();
    if (cart.ram == NULL || !cart.hasBattery || memcmp(cart.ram,saved,cart.ramSize) == 0 || !_StartSaving()) return;
    while (saving >= 0) _SavePiece();
}

// *******************************************************************************************
//
//                                      Its memory
//
// *******************************************************************************************

/**
 * @brief      Where an address is in a memory that is smaller, and repeats. If its size isn't a power of 2, the biggest part that is
 *             comes first, and then the rest, repeated.
 */
uint32_t CARMirror(uint32_t a,uint32_t size) {
    if (size == 0) return 0;
    uint32_t base = 0,mask = 0x800000;
    while (a >= size) {
        while (!(a & mask)) mask >>= 1;
        a -= mask;
        if (size > mask) { size -= mask;base += mask; }
        mask >>= 1;
    }
    return base + a;
}

void CARMapROM(int bank,int page,uint32_t at) {
    const uint32_t a = (bank << 16) | (page << C816_PAGE_BITS);
    mchReads[a >> C816_PAGE_BITS].base = (uintptr_t)cart.rom + CARMirror(at,cart.romSize) - a;
}

/**
 * @brief      The battery's memory, in a page of a bank. If it is less than a page, CARRead() does it.
 */
static void _MapRAM(int bank,int page,uint32_t at) {
    if (cart.ramSize < 0x2000) return;
    const uint32_t a = (bank << 16) | (page << C816_PAGE_BITS);
    mchReads[a >> C816_PAGE_BITS].base = mchWrites[a >> C816_PAGE_BITS].base = (uintptr_t)cart.ram + CARMirror(at,cart.ramSize) - a;
}

static bool _HasRAMAt(int bank) { return cart.ramSize != 0 && (bank & 0x7F) >= 0x70 && (bank & 0x7F) < 0x7E; }

void CARMap(void) {
    if (!CARIsIn()) return;
    for (int bank = 0;bank < 256;bank++) {
        const int low = bank & 0x7F;
        for (int page = 0;page < 8;page++) {
            const uint32_t a = page << C816_PAGE_BITS;
            switch (cart.map) {
                case CAR_HIROM: case CAR_SPC7110ROM:
                    if ((low & 0x40) || page >= 4) CARMapROM(bank,page,((low & 0x3F) << 16) | a);
                    else if (page == 3 && (low & 0x20)) _MapRAM(bank,page,(low & 0x1F) * 0x2000);
                    break;
                case CAR_EXHIROM:
                    if ((low & 0x40) || page >= 4) CARMapROM(bank,page,((bank & 0x80) ? 0 : 0x400000) | ((low & 0x3F) << 16) | a);
                    else if (page == 3 && (low & 0x20)) _MapRAM(bank,page,(low & 0x1F) * 0x2000);
                    break;
                case CAR_EXLOROM:
                    if (page >= 4) CARMapROM(bank,page,((bank & 0x80) ? 0 : 0x400000) | (low << 15) | (a & 0x7FFF));
                    else if (_HasRAMAt(bank)) _MapRAM(bank,page,((low - 0x70) << 15) | a);
                    break;
                default:
                    if (page >= 4) CARMapROM(bank,page,(low << 15) | (a & 0x7FFF));
                    else if (_HasRAMAt(bank)) _MapRAM(bank,page,((low - 0x70) << 15) | a);
                    else if (low & 0x40) CARMapROM(bank,page,(low << 15) | (a & 0x7FFF));
                    break;
            }
        }
    }
    if (carChip != NULL && carChip->map != NULL) carChip->map();
}

void CARReset(void) { if (carChip != NULL && carChip->reset != NULL) carChip->reset(); }

/**
 * @brief      A small battery memory, which repeats inside a page.
 */
static uint8_t *_SmallRAM(uint32_t a) {
    if (cart.ramSize == 0 || cart.ramSize >= 0x2000) return NULL;
    const int bank = a >> 16,at = a & 0xFFFF;
    if (cart.map == CAR_LOROM || cart.map == CAR_EXLOROM) return (_HasRAMAt(bank) && at < 0x8000) ? cart.ram + (at & (cart.ramSize - 1)) : NULL;
    return (!(bank & 0x40) && (bank & 0x20) && at >= 0x6000 && at < 0x8000) ? cart.ram + (at & (cart.ramSize - 1)) : NULL;
}

int CARRead(uint32_t a) {
    if (carChip != NULL && carChip->read != NULL) { const int v = carChip->read(a);if (v >= 0) return v; }
    const uint8_t *r = _SmallRAM(a);
    return (r != NULL) ? *r : -1;
}

bool CARWrite(uint32_t a,uint8_t d) {
    if (carChip != NULL && carChip->write != NULL && carChip->write(a,d)) return true;
    uint8_t *r = _SmallRAM(a);
    if (r == NULL) return false;
    *r = d;
    return true;
}
