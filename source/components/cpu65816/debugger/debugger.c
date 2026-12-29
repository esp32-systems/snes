// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      debugger.c
//      Purpose :   65C816 debugger : keys, running, stopping, stepping and breakpoints.
//      Date :      24th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Running, the CPU runs at full speed, unless there is a breakpoint. Then it is an instruction at a time, and each is
//      looked at. Scroll Lock is checked a few times a frame. Stopped, DBGExecute() waits here (keeping the display, USB and
//      keys going) until it is told to step or run.
//
//          Scroll Lock Stop (running), and show the debugger ; stopped, run
//          F5, ESC     Run
//          F7          Step one instruction
//          F8          Step over a JSR or JSL
//          F9          Breakpoint at the top of the disassembly (again : none)
//          F2          The disassembly back to the PC
//          F1          Reset the machine
//          F10         The other processor, the SPC700, or back. Each has its own breakpoint and addresses
//          F3          The memory as the processor sees it, or those that it can't see. F4, F6 : the one before, after
//          Up, Down    The memory before, after : a screenful
//          0-9 A-F     The disassembly's address ; with SHIFT or CTRL, the memory's
//          TAB         Held, shows the machine's display
//

#include "common_module.h"
#include "keyboard_module.h"
#include "sound_module.h"
#include "usb_keycodes.h"
#include "cpu65816.h"
#include "spc700_module.h"
#include "c816_debugger.h"
#include "debugger_local.h"

#define KEY_CALLS   (256)                                                           // Running, the keys are checked every so many
                                                                                    // calls : a few times a frame.

static int callsLeft = 0;

DEBUGGERSTATE dbg = {
    .running = true,
    .memory = -1,
    .breakpoint = -1,
    .stepBreakpoint = -1
};
uint8_t (*dbgPeek)(uint32_t address) = NULL;
DBGINFOFUNCTION dbgInfo = NULL;
int64_t (*dbgClock)(void) = NULL;
int64_t dbgFrameAt = 0;
const DBGMEMORY *dbgMemories = NULL;
static int memoryCount = 0,memoryShown = 0;                                         // memoryShown : F3 goes back to it
static void (*syncSound)(void) = NULL;
static struct { uint32_t dataAddress;int breakpoint; } other = { 0,-1 };            // Those of the processor that isn't shown
static DBGRUNFUNCTION execute = NULL,step = NULL;
static void (*machineReset)(void) = NULL;
static void (*idle)(void) = NULL;

static bool startStopped = false,started = false;
static bool stepRequest = false,resetRequest = false,runRequest = false;
static bool runOnRelease = false;                                                   // Run when the key that asked is up.
static uint32_t lastKeyCheck,lastDraw;
static volatile bool pressed[256];                                                  // Since they were last looked at : DBGKeyPressed()
static bool hit[256];                                                               // Those that were, at this look

/**
 * @brief      The machine's part : reading memory, its own lines, and resetting it.
 */
void DBGSetMachine(uint8_t (*peek)(uint32_t address),DBGINFOFUNCTION info,void (*reset)(void),int64_t (*clock)(void)) {
    dbgPeek = peek;dbgInfo = info;machineReset = reset;dbgClock = clock;
}

void DBGSetCPU(DBGRUNFUNCTION all,DBGRUNFUNCTION one) { execute = all;step = one; }

/**
 * @brief      The machine calls this as each frame begins, as the debugger shows the time since then.
 */
void DBGNewFrame(void) { if (dbgClock != NULL) dbgFrameAt = dbgClock(); }

void DBGSetMemories(const DBGMEMORY *memories,int count) { dbgMemories = memories;memoryCount = count; }
void DBGSetSound(void (*sync)(void)) { syncSound = sync; }

void DBGSetIdle(void (*function)(void)) { idle = function; }

void DBGStartStopped(void) {
    startStopped = true;
}

bool DBGIsShowing(void) {
    return dbg.showing;
}

bool DBGIsStopped(void) {
    return !dbg.running;
}

// *******************************************************************************************
//
//                                  Running and stopping
//
// *******************************************************************************************

static uint32_t _PC(void) { return dbg.isSound ? spc.pc : (uint32_t)((c816.pbr << 16) | c816.pc); }

/**
 * @brief      Show the other processor.
 */
static void _Change(void) {
    const uint32_t data = dbg.dataAddress;
    const int at = dbg.breakpoint;
    dbg.isSound = !dbg.isSound;
    dbg.dataAddress = other.dataAddress;dbg.breakpoint = other.breakpoint;dbg.codeAddress = _PC();
    other.dataAddress = data;other.breakpoint = at;
}

static void _Redraw(void) {
    DBGDrawScreen();
    DBGPlatformShow();
    lastDraw = COMClock();
}

/**
 * @brief      Stop : sound off, the screen showing the PC.
 */
static void _Stop(void) {
    dbg.running = false;
    dbg.stepBreakpoint = -1;spcBreaks[1] = -1;spcSteps = 0;
    dbg.codeAddress = _PC();
    DBGPlatformSound(false);
    dbg.showing = true;
    for (int i = 0;i < 256;i++) pressed[i] = false;                                 // (Those were for the machine.)
    _Redraw();
}

/**
 * @brief      Run (F5, or stepping over). If the PC is on a breakpoint, that instruction is run first.
 */
static void _Run(C816STATE *c) {
    if (!dbg.isSound && ((int)_PC() == dbg.breakpoint || (int)_PC() == dbg.stepBreakpoint)) step(c);
    spcHeld = false;spcBreaks[0] = dbg.isSound ? dbg.breakpoint : other.breakpoint;
    dbg.running = true;
    dbg.showing = false;
    DBGPlatformShow();
    DBGPlatformSound(true);
}

/**
 * @brief      Where step over stops : after a JSR or JSL at the address, else -1 (it is just a step).
 */
int DBGStepOverAddress(uint32_t address) {
    if (dbg.isSound) {                                                              // CALL, PCALL, TCALL and BRK
        const uint8_t op = SPCPeek(address);
        const int size = (op == 0x3F) ? 3 : (op == 0x4F) ? 2 : ((op & 15) == 1 || op == 0x0F) ? 1 : 0;
        return (size != 0) ? (int)((address + size) & 0xFFFF) : -1;
    }
    const uint8_t op = dbgPeek(address);
    const int size = (op == 0x20 || op == 0xFC) ? 3 : (op == 0x22) ? 4 : 0;         // (They stay in the bank.)
    return (size != 0) ? (int)((address & 0xFF0000) | ((address + size) & 0xFFFF)) : -1;
}

// *******************************************************************************************
//
//                                          Keys
//
// *******************************************************************************************

static const uint8_t hexKeys[16] = {
    KEY_0,KEY_1,KEY_2,KEY_3,KEY_4,KEY_5,KEY_6,KEY_7,KEY_8,KEY_9,KEY_A,KEY_B,KEY_C,KEY_D,KEY_E,KEY_F
};

/**
 * @brief      A key has been pressed. (This is in the keyboard's task.) It is kept until the debugger looks, so one that is
 *             let go again before that isn't missed.
 *
 * @param[in]  code  Its USB code
 */
void DBGKeyPressed(uint8_t code) { pressed[code] = true; }

/**
 * @brief      Take the keys pressed since last time, into hit[].
 */
static void _TakeKeys(void) {
    for (int i = 0;i < 256;i++) {
        hit[i] = pressed[i];
        if (hit[i]) pressed[i] = false;
    }
}

/**
 * @brief      Check the keys (at most once a millisecond), acting on those that have gone
 *             down.
 */
static void _Keys(void) {
    uint32_t now = COMClock();
    if (now == lastKeyCheck) return;
    lastKeyCheck = now;
    bool keys[256];
    for (int i = 0;i < 256;i++) keys[i] = KBDIsUSBKeyDown(i);
    _TakeKeys();
    #define PRESSED(k)  (hit[k])
    bool changed = false;
    if (dbg.running) {
        if (PRESSED(KEY_SCROLLLOCK)) _Stop();
    } else {
        if (PRESSED(KEY_F1)) resetRequest = true;
        for (int i = 0;i < 16;i++) {                                                // Hex digits into the code address,
            if (PRESSED(hexKeys[i])) {                                              // with SHIFT or CTRL the data address.
                bool data = KBDIsKeyDown(KBD_MODIFIER);
                uint32_t *a = data ? &dbg.dataAddress : &dbg.codeAddress;
                *a = ((*a << 4) | i) & (dbg.isSound ? 0xFFFF : 0xFFFFFF);
                changed = true;
            }
        }
        if (PRESSED(KEY_F3) && memoryCount != 0) { dbg.memory = (dbg.memory < 0) ? memoryShown : -1;changed = true; }
        if (dbg.memory >= 0 && (PRESSED(KEY_F4) || PRESSED(KEY_F6))) {
            memoryShown = dbg.memory = (dbg.memory + (PRESSED(KEY_F6) ? 1 : memoryCount - 1)) % memoryCount;changed = true;
        }
        if (PRESSED(KEY_UP)) { dbg.dataAddress = (dbg.dataAddress - DBG_SCREENFUL) & 0xFFFFFF;changed = true; }
        if (PRESSED(KEY_DOWN)) { dbg.dataAddress = (dbg.dataAddress + DBG_SCREENFUL) & 0xFFFFFF;changed = true; }
        if (PRESSED(KEY_F10) && syncSound != NULL) { _Change();changed = true; }
        if (PRESSED(KEY_F2)) { dbg.codeAddress = _PC();changed = true; }
        if (PRESSED(KEY_F5) || PRESSED(KEY_ESC) || PRESSED(KEY_SCROLLLOCK)) runOnRelease = true;
        if (runOnRelease && !keys[KEY_F5] && !keys[KEY_ESC] && !keys[KEY_SCROLLLOCK]) {
            runOnRelease = false;runRequest = true;                                 // Run once the key is up, so the
        }                                                                           // program doesn't see it.
        if (PRESSED(KEY_F7)) stepRequest = true;
        if (PRESSED(KEY_F8)) {
            const int to = DBGStepOverAddress(_PC());
            if (dbg.isSound) spcBreaks[1] = to; else dbg.stepBreakpoint = to;
            if (to < 0) stepRequest = true; else runRequest = true;
        }
        if (PRESSED(KEY_F9)) {
            dbg.breakpoint = (dbg.breakpoint == (int)dbg.codeAddress) ? -1 : dbg.codeAddress;
            changed = true;
        }
        bool showing = !keys[KEY_TAB];                                              // TAB held : the display.
        if (showing != dbg.showing) { dbg.showing = showing;changed = true; }
    }
    if (changed) _Redraw();
}

// *******************************************************************************************
//
//                                      Running the CPU
//
// *******************************************************************************************

/**
 * @brief      Is there anything to stop for, in either ?
 */
static inline bool _IsWatching(void) {
    return dbg.breakpoint >= 0 || other.breakpoint >= 0 || dbg.stepBreakpoint >= 0 || spcSteps != 0 || spcBreaks[1] >= 0 || spcHeld;
}

/**
 * @brief      Run it, under the debugger. Stopped, it waits here, and goes back with nothing run only if the application is
 *             being closed.
 */
static void __attribute__((noinline)) _Execute(C816STATE *c) {
    if (!started) {
        started = true;
        DBGPlatformStart();
        if (startStopped) _Stop();
    }
    if (callsLeft < 0 || pressed[KEY_SCROLLLOCK] || !dbg.running) { callsLeft = KEY_CALLS;_Keys(); }
    while (true) {
        if (resetRequest) {                                                         // F1
            resetRequest = false;
            if (machineReset != NULL) machineReset();
            spcHeld = false;spcSteps = 0;
            dbg.codeAddress = _PC();
            _Redraw();
            return;
        }
        if (dbg.running) break;
        if (runRequest) { runRequest = false;_Run(c);break; }
        if (stepRequest) {
            stepRequest = false;
            if (dbg.isSound) { spcHeld = false;spcSteps = 1;dbg.running = true;break; } // (The CPU runs on until it has done one.)
            step(c);
            dbg.codeAddress = _PC();
            _Redraw();
            return;
        }
        if (!COMAppRunning()) return;                                               // Closed : let the application end.
        COMUpdate();
        if (idle != NULL) idle();
        _Keys();
        if (COMClock() - lastDraw >= 100) _Redraw();
    }
    const int breakpoint = dbg.isSound ? other.breakpoint : dbg.breakpoint;
    if (!_IsWatching()) { execute(c);return; }
    while (c->left > 0 && !c->halt) {
        if (spcHeld) { if (!dbg.isSound) _Change();_Stop();return; }                // The SPC700 has stopped.
        step(c);
        if (spcSteps != 0 || spcBreaks[0] >= 0 || spcBreaks[1] >= 0) syncSound();
        const int pc = (c816.pbr << 16) | c816.pc;
        if (pc == breakpoint || pc == dbg.stepBreakpoint) { if (dbg.isSound) _Change();_Stop();return; }
    }
}

/**
 * @brief      Run it, under the debugger. Nearly always there is nothing for it to do : it is running, and it isn't time to look
 *             at the keys (all of them, so not at each line).
 */
void KEEPINRAM(DBGExecute)(C816STATE *c) {
    if (--callsLeft < 0 || pressed[KEY_SCROLLLOCK] || !dbg.running || _IsWatching()) _Execute(c); else execute(c);
}

void DBGAfterReset(void) { DBGNewFrame(); }
