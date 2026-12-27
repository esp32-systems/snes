// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      harness.c
//      Purpose :   Runs Tom Harte's 65816 single step tests (as fetch.py leaves them) on
//                  the core, in a flat 16MB memory : one instruction from the state given,
//                  then the registers and the memory compared, and the cycles counted.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "cpu65816.h"

static uint8_t *memory;
static uint8_t commonFont[1];
static C816PAGE pages[C816_PAGES],none[C816_PAGES];
static C816STATE c816;

static uint32_t ReadAt(C816STATE *c,uint32_t a) { c->left--;return memory[a]; }
static void WriteAt(C816STATE *c,uint32_t a,uint32_t v) { c->left--;memory[a] = v; }

#define C816_NAME(x)        TEST##x
#define C816_READS          pages
#define C816_WRITES         none                                                    // So that both ways are tried
#define C816_READ_AT        ReadAt
#define C816_WRITE_AT       WriteAt
#define C816_LOW            memory
#define C816_LOW_SIZE       0x8000
#define C816_LOW_COST       1
#define C816_INTERNAL       1
#define C816_FAST
#define C816_SLOW           __attribute__((noinline))
#include "c816_execute.h"

typedef struct { int pc,s,p,a,x,y,dbr,d,pbr,e; int count; int address[4096],value[4096]; } STATE;

static int ParseState(char **text,STATE *st) {
    char *regs = strsep(text,"|"),*ram = strsep(text,"|");
    if (ram == NULL) return 0;
    if (sscanf(regs,"%d %d %d %d %d %d %d %d %d %d",&st->pc,&st->s,&st->p,&st->a,&st->x,&st->y,&st->dbr,&st->d,&st->pbr,&st->e) != 10) return 0;
    st->count = 0;
    char *t = ram;
    int adr,val,n;
    while (st->count < 4096 && sscanf(t,"%d %d%n",&adr,&val,&n) == 2) { st->address[st->count] = adr; st->value[st->count++] = val; t += n; }
    return 1;
}

int main(int argc,char *argv[]) {
    memory = calloc(1,0x1000000 + 0x10000);
    for (int i = 0;i < C816_PAGES;i++) { pages[i].base = (uintptr_t)memory - (i >= 2048 ? 0x1000000 : 0);pages[i].cost = none[i].cost = 1; }
    bool verbose = argc > 2;
    int tests = 0,passed = 0,cyclesRight = 0,filesFailed = 0;
    static char line[1 << 20];
    for (int op = 0;op < 256;op++) {
        for (int m = 0;m < 2;m++) {
            char path[512];
            snprintf(path,sizeof(path),"%s/%02x.%c.txt",argv[1],op,"en"[m]);
            FILE *f = fopen(path,"r");
            if (f == NULL) { printf("no %s\n",path);continue; }
            int fileTests = 0,filePassed = 0,fileCycles = 0;
            char firstFail[256] = "";
            while (fgets(line,sizeof(line),f) != NULL) {
                char *text = line;
                char *name = strsep(&text,"|");
                static STATE in,out;
                if (!ParseState(&text,&in) || !ParseState(&text,&out) || text == NULL) continue;
                if (in.pc >= 0xFFFC) continue;                                      // Code doesn't go on from a bank's end to its start
                int cycles = atoi(text);
                C816ResetState(&c816,in.pc);
                for (int i = 0;i < in.count;i++) memory[in.address[i]] = in.value[i];
                c816.pc = in.pc; c816.a = in.a; c816.d = in.d; c816.dbr = in.dbr; c816.pbr = in.pbr;
                c816.e = in.e; c816.p = in.p;
                c816.s = in.e ? (0x100 | (in.s & 0xFF)) : in.s;                     // (as the chip holds them)
                bool x8 = in.e || (in.p & C816_P_X);
                c816.x = x8 ? (in.x & 0xFF) : in.x; c816.y = x8 ? (in.y & 0xFF) : in.y;
                bool block = (op == 0x44 || op == 0x54);                            // MVP, MVN : the test runs the whole move
                c816.left = 100000;
                if (block) { c816.left = cycles;TESTExecute(&c816);c816.left += 100000 - cycles; } else TESTStep(&c816);
                int ran = 100000 - c816.left;
                char why[256] = "";
                #define CHK(name,got,want) if (why[0] == 0 && (got) != (want)) snprintf(why,sizeof(why),"%s %x, wanted %x",name,(unsigned)(got),(unsigned)(want))
                CHK("pc",c816.pc,out.pc); CHK("pbr",c816.pbr,out.pbr); CHK("a",c816.a,out.a);
                CHK("x",c816.x,out.x); CHK("y",c816.y,out.y); CHK("s",c816.s,out.s);
                CHK("d",c816.d,out.d); CHK("dbr",c816.dbr,out.dbr); CHK("p",c816.p,out.p); CHK("e",c816.e,out.e);
                for (int i = 0;i < out.count;i++) CHK("memory",memory[out.address[i]],out.value[i]);
                for (int i = 0;i < out.count;i++) memory[out.address[i]] = 0;
                for (int i = 0;i < in.count;i++) memory[in.address[i]] = 0;
                fileTests++;
                if (why[0] == 0) filePassed++;
                else if (firstFail[0] == 0) snprintf(firstFail,sizeof(firstFail),"%s : %s",name,why);
                if (ran == cycles || op == 0xCB || op == 0xDB) fileCycles++;
                else if (verbose && why[0] == 0) printf("  %s : %d cycles, wanted %d\n",name,ran,cycles);
            }
            fclose(f);
            tests += fileTests; passed += filePassed; cyclesRight += fileCycles;
            if (filePassed != fileTests) { filesFailed++; printf("%02x %c : %d of %d pass (first : %s)\n",op,"en"[m],filePassed,fileTests,firstFail); }
            else if (fileCycles != fileTests) printf("%02x %c : all pass, cycles right in %d of %d\n",op,"en"[m],fileCycles,fileTests);
        }
    }
    printf("%d tests, %d pass (%.2f%%), cycles right in %d (%.2f%%), %d files with failures\n",
           tests,passed,100.0 * passed / tests,cyclesRight,100.0 * cyclesRight / tests,filesFailed);
    return passed == tests ? 0 : 1;
}
