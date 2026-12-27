// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      harness.c
//      Purpose :   Runs the SPC700's single step tests (as fetch.py leaves them)
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#define IS_REGISTER(a) (0)                                                          // All of it is memory
#include "../src/spc700.c"

uint8_t SPCReadDSP(uint8_t reg,int64_t time) { return 0; }
void SPCWriteDSP(uint8_t reg,uint8_t data,int64_t time) { }

typedef struct { int r[6],count,address[64],value[64]; } STATE;

static bool _Parse(char **text,STATE *s) {
    char *regs = strsep(text,"|"),*ram = strsep(text,"|");
    if (ram == NULL || sscanf(regs,"%d %d %d %d %d %d",&s->r[0],&s->r[1],&s->r[2],&s->r[3],&s->r[4],&s->r[5]) != 6) return false;
    int n;
    for (s->count = 0;s->count < 64 && sscanf(ram,"%d %d%n",&s->address[s->count],&s->value[s->count],&n) == 2;s->count++) ram += n;
    return true;
}

int main(int argc,char *argv[]) {
    SPCInitialise();
    static char line[100000];
    int tests = 0,passed = 0,right = 0;
    for (int op = 0;op < 256;op++) {
        char path[512],first[256] = "";
        snprintf(path,sizeof(path),"%s/%02x.txt",argv[1],op);
        FILE *f = fopen(path,"r");
        if (f == NULL) { printf("no %s\n",path);continue; }
        int here = 0,good = 0,timed = 0;
        while (fgets(line,sizeof(line),f) != NULL) {
            char *text = line,*name = strsep(&text,"|");
            STATE i,o;
            if (!_Parse(&text,&i) || !_Parse(&text,&o) || i.r[0] >= 0xFFFD) continue;
            const int cycles = atoi(text);
            SPCReset();control = 0;
            for (int n = 0;n < i.count;n++) spcMemory[i.address[n]] = i.value[n];
            spc.pc = i.r[0];spc.a = i.r[1];spc.x = i.r[2];spc.y = i.r[3];spc.sp = i.r[4];spc.psw = i.r[5];spc.stopped = false;
            const int64_t before = spc.now - spc.left;
            SPCStep();
            const int ran = (int)(spc.now - spc.left - before);
            const int got[6] = { spc.pc,spc.a,spc.x,spc.y,spc.sp,spc.psw };
            char why[128] = "";
            for (int n = 0;n < 6;n++) if (got[n] != o.r[n]) snprintf(why,sizeof(why),"register %d is %x, not %x",n,got[n],o.r[n]);
            for (int n = 0;n < o.count;n++) if (spcMemory[o.address[n]] != o.value[n]) snprintf(why,sizeof(why),"%x is %x, not %x",o.address[n],spcMemory[o.address[n]],o.value[n]);
            for (int n = 0;n < o.count;n++) spcMemory[o.address[n]] = 0;
            here++;
            if (why[0] == 0) good++; else if (first[0] == 0) snprintf(first,sizeof(first),"%s : %s",name,why);
            if (ran == cycles || spc.stopped) timed++;
        }
        fclose(f);
        tests += here;passed += good;right += timed;
        if (good != here || timed != here) printf("%02x : %d of %d pass, %d take the right time. %s\n",op,good,here,timed,first);
    }
    printf("%d tests, %d pass, %d take the right time\n",tests,passed,right);
    return passed == tests ? 0 : 1;
}
