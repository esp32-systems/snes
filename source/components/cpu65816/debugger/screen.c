// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      screen.c
//      Purpose :   65C816 debugger screen, as a grid of characters.
//      Date :      24th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      A grid of GRID_WIDTH x GRID_HEIGHT characters (5 x 7 font in 6 x 8 cells), which
//      platform.c shows. Columns are from 0, after a blank column on the left :
//
//          Rows 0-15, columns 0-21     Disassembly from the code address
//          Rows 0-7, columns 24-32     Registers
//          Rows 0-7, columns 35-37     Flags N V M X D I Z C, one a line, and if it is a 6502
//          Rows 9-11, columns 34-39    Interrupt, waiting, the breakpoint
//          Rows 8-15, columns 24-      The machine's lines, then cycles
//          Rows 17-24                  Memory from the data address
//

#include <stdio.h>
#include <string.h>
#include "common_module.h"
#include "cpu65816.h"
#include "spc700_module.h"
#include "c816_debugger.h"
#include "debugger_local.h"

#define CODE_LINES      (16)
#define MEMORY_LINES    (8)
#define MEMORY_WIDTH    (39)
#define LEFT_MARGIN     (1)

DBGCELL dbgGrid[GRID_HEIGHT][GRID_WIDTH];
uint8_t dbgRowShift[GRID_HEIGHT];
static DBGCELL work[GRID_HEIGHT][GRID_WIDTH];
static uint8_t workShift[GRID_HEIGHT];
const uint16_t dbgColours[5] = { 0x004,0x0F0,0x0FF,0xFF0,0xF00 };

static __attribute__((noinline)) void _Text(int col,int row,const char *text,int colour,int background) {
    for (col += LEFT_MARGIN;*text != '\0' && col < GRID_WIDTH - LEFT_MARGIN;text++,col++) {
        int c = (uint8_t)*text;
        if (c < 0x20 || c > 0x7F) c = '?';
        work[row][col].character = c;
        work[row][col].colours = (colour << 4) | background;
    }
}

static void _Hex(int col,int row,uint32_t value,int digits,int colour,int background) {
    char buffer[12];
    snprintf(buffer,sizeof(buffer),"%0*X",digits,(unsigned)value);
    _Text(col,row,buffer,colour,background);
}

/**
 * @brief      A line of the machine's own : names and values in turn, with a tab between each, "LN\t123\tBK\t4". They go under
 *             the registers, the names and values each in their own columns.
 *
 * @param[in]  row     Where
 * @param[in]  first   0, or 2 to start in the right hand pair of columns
 * @param[in]  end     The column to stop before
 */
static void _Fields(int row,int first,int end,const char *text) {
    static const uint8_t columns[5] = { 23,27,33,36,40 };                           // Name, value, name, value
    for (int i = first;i < 4;i++) {
        const char *tab = strchr(text,'\t');
        int length = (tab != NULL) ? (int)(tab - text) : (int)strlen(text),room = ((tab != NULL) ? columns[i + 1] : end) - columns[i];
        char part[20];
        if (tab != NULL && (i & 1)) room--;                                         // (A space before the next name)
        if (columns[i] + room > end) room = end - columns[i];
        if (length > room) length = room;
        if (length > 0) { memcpy(part,text,length);part[length] = '\0';_Text(columns[i],row,part,(i & 1) ? DBG_DATA : DBG_ADDRESS,DBG_BACKGROUND); }
        if (tab == NULL) return;
        text = tab + 1;
    }
}

static uint8_t _SoundByte(uint32_t address) { return SPCPeek(address); }

/**
 * @brief      Fill the grid with the debugger screen.
 */
void DBGDrawScreen(void) {
    for (int row = 0;row < GRID_HEIGHT;row++) {
        workShift[row] = 0;
        for (int col = 0;col < GRID_WIDTH;col++) {
            work[row][col].character = ' ';
            work[row][col].colours = DBG_BACKGROUND;
        }
    }
    char buffer[48];
    uint32_t a = dbg.codeAddress;                                                   // Disassembly
    const uint32_t pc = dbg.isSound ? spc.pc : (uint32_t)((c816.pbr << 16) | c816.pc);
    const int digits = dbg.isSound ? 4 : 6;
    int flags = c816.p;                                                             // REP and SEP are followed, from the PC on.
    for (int row = 0;row < CODE_LINES;row++) {
        bool isPC = (a == pc);
        if (isPC) flags = c816.p;
        _Hex(0,row,a,digits,isPC ? DBG_HIGHLIGHT : DBG_ADDRESS,((int)a == dbg.breakpoint) ? DBG_BREAKPOINT : DBG_BACKGROUND);
        const int size = dbg.isSound ? SPCDisassemble(a,_SoundByte,buffer) : C816Disassemble(a,&flags,dbgPeek,buffer);
        buffer[21 - digits] = '\0';
        _Text(digits + 1,row,buffer,isPC ? DBG_HIGHLIGHT : DBG_DATA,DBG_BACKGROUND);
        a = (a & 0xFF0000) | ((a + size) & 0xFFFF);
    }

    struct { const char *name;int value,digits; } cpu[] = {                         // Registers
        { "A",c816.a,4 },{ "X",c816.x,4 },{ "Y",c816.y,4 },{ "SP",c816.s,4 },{ "PC",(int)pc,6 },{ "D",c816.d,4 },{ "DBR",c816.dbr,2 }
    },sound[] = {
        { "A",spc.a,2 },{ "X",spc.x,2 },{ "Y",spc.y,2 },{ "SP",spc.sp,2 },{ "PC",spc.pc,4 },{ "",0,0 },{ "",0,0 }
    },*regs = dbg.isSound ? sound : cpu;
    for (int i = 0;i < 7;i++) {
        if (regs[i].digits == 0) continue;
        _Text(23,i,regs[i].name,DBG_ADDRESS,DBG_BACKGROUND);
        _Hex(27,i,regs[i].value,regs[i].digits,DBG_DATA,DBG_BACKGROUND);
    }
    if (dbg.isSound) _Text(23,6,"SPC700",DBG_HIGHLIGHT,DBG_BACKGROUND);
    if (dbg.memory >= 0) { _Text(23,7,"F3",DBG_HIGHLIGHT,DBG_BACKGROUND);_Text(27,7,dbgMemories[dbg.memory].name,DBG_HIGHLIGHT,DBG_BACKGROUND); } // What the memory below is

    static const char *flagNames[2][8] = { { "N","V","M","X","D","I","Z","C" },{ "N","V","P","B","H","I","Z","C" } }; // Flags, 0 or 1
    const int p = dbg.isSound ? spc.psw : c816.p;
    for (int i = 0;i < 8;i++) {
        _Text(35,i,flagNames[dbg.isSound][i],DBG_ADDRESS,DBG_BACKGROUND);
        _Text(37,i,(p & (0x80 >> i)) ? "1" : "0",DBG_DATA,DBG_BACKGROUND);
    }
    if (c816.e && !dbg.isSound) _Text(39,0,"E",DBG_HIGHLIGHT,DBG_BACKGROUND);
    if (c816.irq != 0) _Text(33,9,"IRQ",DBG_HIGHLIGHT,DBG_BACKGROUND);
    if (c816.waiting || c816.stopped) _Text(37,9,c816.stopped ? "STP" : "WAI",DBG_HIGHLIGHT,DBG_BACKGROUND);
    _Text(33,10,"BREAK",DBG_ADDRESS,DBG_BACKGROUND);
    if (dbg.breakpoint >= 0) _Hex(33,11,dbg.breakpoint,digits,DBG_DATA,DBG_BACKGROUND);
    else _Text(33,11,"------",DBG_DATA,DBG_BACKGROUND);

    if (dbgInfo != NULL) {                                                          // The machine's own lines
        for (int i = 0;i < 7;i++) {
            buffer[0] = '\0';
            dbgInfo(i,buffer);
            _Fields(8 + i,0,(i >= 1 && i <= 3) ? 32 : 40,buffer);                   // (Not over the breakpoint)
        }
    }
    _Text(23,15,"CY",DBG_ADDRESS,DBG_BACKGROUND);                                   // Master clocks since the frame began, in decimal
    snprintf(buffer,sizeof(buffer),"%-8u",(unsigned)(dbgClock() - dbgFrameAt));
    _Text(27,15,buffer,DBG_DATA,DBG_BACKGROUND);

    const uint32_t last = (dbg.memory >= 0) ? dbgMemories[dbg.memory].size - 1 : dbg.isSound ? 0xFFFF : 0xFFFFFF; // (The sizes needn't be powers of 2.)
    dbg.dataAddress %= last + 1;
    a = dbg.dataAddress;                                                            // Memory, centred.
    for (int row = CODE_LINES+1;row < CODE_LINES+1+MEMORY_LINES;row++) {
        workShift[row] = (GRID_WIDTH - 2 * LEFT_MARGIN - MEMORY_WIDTH) * CELL_WIDTH / 2;
        _Hex(0,row,a,6,DBG_ADDRESS,DBG_BACKGROUND);
        for (int col = 0;col < 8;col++) {
            const DBGMEMORY *m = (dbg.memory >= 0) ? &dbgMemories[dbg.memory] : NULL;
            const uint8_t c = (m != NULL) ? m->read(a) : dbg.isSound ? SPCPeek(a) : dbgPeek(a);
            _Hex(7+col*3,row,c,2,DBG_DATA,DBG_BACKGROUND);
            char ch[2] = { (char)((c >= 0x20 && c < 0x7F) ? c : '.'),'\0' };
            _Text(31+col,row,ch,DBG_DATA,DBG_BACKGROUND);
            a = (a == last) ? 0 : a + 1;
        }
    }

    for (int row = 0;row < GRID_HEIGHT;row++) {                                     // Copy the changes to the screen.
        dbgRowShift[row] = workShift[row];
        for (int col = 0;col < GRID_WIDTH;col++) {
            if (work[row][col].character != dbgGrid[row][col].character ||
                        work[row][col].colours != dbgGrid[row][col].colours) dbgGrid[row][col] = work[row][col];
        }
    }
}
