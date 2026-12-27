// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      main.c
//      Purpose :   Super Nintendo emulator
//      Date :      26th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Options, on the PC :
//
//          -start <file>       A cartridge (.sfc, .smc, or a .zip with one in it) on the storage
//          -load <file>        One from the PC
//          -region <r>         auto, ntsc or pal
//          -shape <n>          0 square pixels, 1 a television's
//          -port1 <kind>       pad, mouse or none
//          -port2 <kind>       pad, mouse, tap (four pads), scope or none
//          -hide <n>           Don't draw : 1, 2, 4 and 8 are the backgrounds, and 16 the objects
//          -turbo              The processor as fast as there is time for
//          -speed <n>          Run at n times the speed, 1-16 ; 0 is flat out
//          -frames <n>         Run for n frames, then close
//          -press <buttons>    Hold gamepads' buttons from given frames : see input.c
//          -screenshot <file>  Save the display (a PPM file on the PC) when it closes
//          -shots <n> <file>   The same each n frames, with the frame's number put in place of a % in its name
//          -dump <file>        Save its 128K of memory when it closes
//          -dumpppu <file>     Save the picture chips' 64K, 256 colours, 544 bytes of objects and 64 registers
//          -state              Say where the processors are when it closes
//          -samples <file>     Save the sound : 16 bits, two channels, 48000Hz
//          -debug              Start stopped, in the debugger (Scroll Lock)
//

#include "snes.h"
#include "snes_module.h"
#include "ppu_module.h"
#include "spc700_module.h"
#include "control_module.h"
#include "network_module.h"
#include "input.h"
#include "menu.h"
#ifdef CPU_DEBUGGER
#include "c816_debugger.h"
#endif
#include <string.h>
#include <strings.h>
#include <stdlib.h>

#define FLAT_OUT_US     (14000)
#define REPORT_FRAMES   (500)
#define MOST_LOADED     (16 * 1024 * 1024)

static int speed = -1;
static FILE *samples = NULL;                                                        // -samples
static uint32_t framesWanted = 0;
static const char *pictureFile = NULL,*dumpFile = NULL,*dumpPictureFile = NULL;
static const char *loadFile = NULL,*startFile = NULL;

static bool wantsState = false;                                                     // -state
static int shotsEach = 0;                                                           // -shots
static const char *shotsFile = NULL;

static void _Port(int port,const char *name) {
    static const char *const names[PORT_KINDS] = { "pad","mouse","tap","scope","none" };
    for (int i = 0;i < PORT_KINDS;i++) if (strcasecmp(name,names[i]) == 0) PADSetPort(port,i);
}

static void _Options(void) {
    for (int i = 0;i < COMArgumentCount();i++) {
        const char *option = COMArgument(i),*value = COMArgument(i + 1);
        #ifdef CPU_DEBUGGER
        if (strcmp(option,"-debug") == 0) DBGStartStopped();
        #endif
        if (strcmp(option,"-turbo") == 0) MCHSetTurbo(true);
        if (strcmp(option,"-state") == 0) wantsState = true;
        if (value == NULL) continue;
        if (strcmp(option,"-shape") == 0) VIDSetShape(atoi(value));
        if (strcmp(option,"-region") == 0) CARSetRegion(strcasecmp(value,"ntsc") == 0 ? 1 : strcasecmp(value,"pal") == 0 ? 2 : 0);
        if (strcmp(option,"-port1") == 0) _Port(0,value);
        if (strcmp(option,"-port2") == 0) _Port(1,value);
        if (strcmp(option,"-hide") == 0) PPUHide(atoi(value));
        if (strcmp(option,"-shots") == 0) { shotsEach = atoi(value);shotsFile = COMArgument(i + 2); }
        if (strcmp(option,"-speed") == 0) speed = atoi(value);
        if (strcmp(option,"-frames") == 0) framesWanted = atoi(value);
        if (strcmp(option,"-screenshot") == 0) pictureFile = value;
        if (strcmp(option,"-dump") == 0) dumpFile = value;
        if (strcmp(option,"-dumpppu") == 0) dumpPictureFile = value;
        if (strcmp(option,"-press") == 0 && !INPSetPresses(value)) LOG("-press %s makes no sense",value);
        if (strcmp(option,"-load") == 0) loadFile = value;
        if (strcmp(option,"-start") == 0) startFile = value;
        if (strcmp(option,"-samples") == 0) samples = fopen(value,"wb");
    }
}

/**
 * @brief      -load : a cartridge from the PC. What it saves is on the storage.
 */
static bool _Load(void) {
    FILE *f = fopen(loadFile,"rb");
    uint8_t *data = (f == NULL) ? NULL : malloc(MOST_LOADED);
    const int size = (data == NULL) ? 0 : (int)fread(data,1,MOST_LOADED,f);
    if (f != NULL) fclose(f);
    if (size == 0) { free(data);LOG("%s can't be loaded",loadFile);return false; }
    const char *name = strrchr(loadFile,'/');
    char where[FS_MAXFILENAMESIZE+1];
    snprintf(where,sizeof(where),"/%s",(name == NULL) ? loadFile : name + 1);
    return CARInsertData(where,data,size);
}

static uint8_t _SoundByte(uint32_t a) { return SPCPeek(a); }

static void _ShowState(void) {
    printf("A %04X X %04X Y %04X S %04X D %04X DBR %02X P %02X E %d%s%s line %d\n",c816.a,c816.x,c816.y,c816.s,c816.d,c816.dbr,c816.p,c816.e,
           c816.waiting ? " waiting" : "",c816.stopped ? " stopped" : "",MCHGetLine());
    uint32_t a = (c816.pbr << 16) | c816.pc;
    int flags = c816.p;
    for (int i = 0;i < 12;i++) {
        char text[48];
        const int size = C816Disassemble(a,&flags,MCHPeek,text);
        printf("%06X %s\n",(unsigned)a,text);
        a = (a & 0xFF0000) | ((a + size) & 0xFFFF);
    }
    printf("4200");
    for (int r = 0;r < 32;r++) printf(" %02X",MCHGetRegister(r));
    printf("\n2100");
    for (int r = 0;r < 0x34;r++) printf(" %02X",PPUPeek(r));
    printf("\nSPC %04X A %02X X %02X Y %02X P %02X SP %02X%s, sends %02X %02X %02X %02X, gets %02X %02X %02X %02X\n",spc.pc,spc.a,spc.x,spc.y,spc.psw,spc.sp,
           spc.stopped ? " stopped" : "",SPCPortRead(0),SPCPortRead(1),SPCPortRead(2),SPCPortRead(3),SPCPeek(0xF4),SPCPeek(0xF5),SPCPeek(0xF6),SPCPeek(0xF7));
    for (int i = 0,at = spc.pc;i < 10;i++) {
        char text[48];
        const int size = SPCDisassemble(at,_SoundByte,text);
        printf("%04X %s\n",at,text);
        at = (at + size) & 0xFFFF;
    }
}

static bool _WritePicture(const char *name) {
    FILE *f = fopen(name,"wb");
    if (f == NULL) { LOG("Can't write %s",name);return false; }
    fprintf(f,"P6\n%d %d\n255\n",DSP_WIDTH,DSP_HEIGHT);
    const uint8_t *p = DSPGetFrameBuffer();
    for (int i = 0;i < DSP_WIDTH * DSP_HEIGHT;i++,p += 3) { fputc(p[2],f);fputc(p[1],f);fputc(p[0],f); }
    return fclose(f) == 0;
}

static bool _SavePicture(void) {
    VIDRedraw();MCHRunFrame(true);
    return _WritePicture(pictureFile);
}

static void _Shots(uint32_t frame) {                                                // -shots : the one after this is drawn too
    if (shotsFile == NULL || shotsEach <= 0) return;
    if ((frame + 1) % shotsEach == 0) MCHDrawNextFrame();
    if (frame % shotsEach != 0) return;
    char name[256];
    const char *place = strchr(shotsFile,'%');
    if (place == NULL) return;
    snprintf(name,sizeof(name),"%.*s%u%s",(int)(place - shotsFile),shotsFile,(unsigned)frame,place + 1);
    _WritePicture(name);
}

static bool _SaveMemory(void) {
    FILE *f = fopen(dumpFile,"wb");
    if (f == NULL) { LOG("Can't write %s",dumpFile);return false; }
    fwrite(MCHWork(),1,0x20000,f);
    return fclose(f) == 0;
}

static bool _SavePictureMemory(void) {
    FILE *f = fopen(dumpPictureFile,"wb");
    if (f == NULL) { LOG("Can't write %s",dumpPictureFile);return false; }
    fwrite(PPUVideo(),2,0x8000,f);fwrite(PPUColours(),2,256,f);fwrite(PPUObjects(),1,544,f);
    for (int r = 0;r < 64;r++) fputc(PPUPeek(r),f);
    return fclose(f) == 0;
}

static void _SaveSamples(void) {                                                    // -samples : a frame's
    static int16_t *buffer = NULL;
    if (buffer == NULL) buffer = malloc(2 * 2048 * sizeof(int16_t));
    for (int count = (buffer != NULL);count > 0;) { count = AUDTake(buffer,2048);fwrite(buffer,4,count,samples); }
}

int MAINPROGRAM(void) {
    MCHTakeMemory();                                                                // (First. MCHInitialise() says if it failed.)
    STGInitialise();
    DSPInitialise();
    HIDInitialise();
    SNDInitialise();
    NETInitialise();
    if (!MCHInitialise()) { LOG("Not enough memory");return 1; }
    const bool hasSound = AUDInitialise(SNDGetSampleFrequency());
    INPInitialise();
    #ifdef CPU_DEBUGGER
    DBGSetIdle(CTLUpdate);
    #endif
    SETSetVolume(SETGetVolume());
    SETLoad();
    _Options();
    if (hasSound && samples == NULL) SNDSetSource(AUDFill);
    if (loadFile != NULL && !_Load()) { LOG("%s can't be used",loadFile);return 1; }
    if (startFile != NULL && !CARInsert(startFile)) { LOG("%s can't be started",startFile);if (framesWanted != 0) return 1; }
    MCHReset();
    if (!CARIsIn() && framesWanted == 0) MENChooseCartridge();
    if (speed >= 0) MCHSetSpeed(speed);
    LOG("SNES started");
    MCHSTATISTICS *s = MCHGetStatistics(),last = *s;
    while (COMAppRunning()) {
        const uint64_t from = COMClockMicroseconds();
        bool enough = false;
        CTLUpdate();
        if (CTLHasNewCartridge()) MENClose();
        if (MENUpdate()) { COMUpdate();continue; }
        INPUpdate();
        while (MCHUpdate()) {
            INPFrame(s->frames);
            _Shots(s->frames);
            if (samples != NULL) _SaveSamples();
            enough = framesWanted != 0 && s->frames >= framesWanted;
            if (s->frames % REPORT_FRAMES == 0 && framesWanted == 0) {
                LOG("%d%% busy, %d of %d drawn, %dus out of step",
                    (int)((s->busy - last.busy) * 100 / ((uint64_t)REPORT_FRAMES * MCHFrameTime())),
                    (int)(s->drawn - last.drawn),REPORT_FRAMES,s->outOfStep);
                last = *s;
            }
            if (enough || MCHGetSpeed() != 0 || COMClockMicroseconds() - from >= FLAT_OUT_US) break;
        }
        if (enough) break;
        COMUpdate();
    }
    CARSave();
    if (samples != NULL) fclose(samples);
    if (wantsState) _ShowState();
    if (pictureFile != NULL && !_SavePicture()) return 1;
    if (dumpFile != NULL && !_SaveMemory()) return 1;
    if (dumpPictureFile != NULL && !_SavePictureMemory()) return 1;
    return 0;
}
