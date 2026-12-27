// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      spc700.c
//      Purpose :   SPC700, the sound's processor, with its timers, ports and memory
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      It is quick in the same ways as the 65C816 (c816_execute.h) : the program counter is a pointer, each instruction goes
//      straight on to the next, and N, Z, C, V and H are kept as the results that they come from.
//
//      Its cycles are 24 of the sound's clock (24.576MHz), so 1.024MHz. An instruction's time is taken before it reads or writes,
//      so a port is used at its end, which is where most do. It is
//      only done if there is time for all of it : done early, the main processor would see what it writes too soon, and some
//      games' loaders only just work. The timers are worked out when they are looked at.
//
//      Its start-up program (IPL) is the console maker's, so it isn't here. _Boot() does what that does instead : it clears the
//      memory from 0 to EF, says AA and BB in the ports, and takes what the main processor sends. So its bytes, from FFC0, can't
//      be read : what is there is the memory's, but for where it starts, at FFFE, which some programs use to go back to it.
//

#include <string.h>
#include <stdlib.h>
#include "spc700_module.h"
#ifndef RUNTIME
#include "esp_heap_caps.h"
#endif

#define BOOT            (0xFFC0)                                                    // Where the start-up program is
#define TIMERS          (3)

SPCSTATE spc;
uint8_t *spcMemory = NULL;

//
//      The ports from the main processor are kept in the memory where they are read, so a pointer can be in them : programs do it.
//
#define in              (spcMemory + 0xF4)
static uint8_t out[4];                                                              // and those to it
static uint8_t control,test,dspAddress;
static struct { uint8_t target,count;uint8_t out;int64_t at;int shift; } timers[TIMERS];
static enum { BOOT_START,BOOT_READY,BOOT_ADDRESS,BOOT_HOW,BOOT_FIRST,BOOT_DATA,BOOT_BYTE } bootAt = BOOT_START;

// *******************************************************************************************
//
//                                      Its registers
//
// *******************************************************************************************

/**
 * @brief      Bring a timer up to a time. They count each 128 cycles, or 16 for the last, whether they are on or not.
 */
static void _Timer(int n,int64_t now) {
    const int64_t ticks = (now >> timers[n].shift) - (timers[n].at >> timers[n].shift);
    timers[n].at = now;
    if (ticks <= 0 || !(control & (1 << n))) return;
    const int target = (timers[n].target == 0) ? 256 : timers[n].target;
    //
    //      The count goes up, and is compared after : if it has been put past the target, it goes round all 256.
    //
    int64_t total = timers[n].count + ticks;
    if (timers[n].count >= target) { if (total < 256) { timers[n].count = total;return; } total -= 256; }
    timers[n].out = (timers[n].out + total / target) & 15;
    timers[n].count = total % target;
}

static uint8_t _ReadRegister(int a,int64_t now) {
    switch (a & 15) {
        case 2: return dspAddress;
        case 3: return SPCReadDSP(dspAddress & 0x7F,now);
        case 4: case 5: case 6: case 7: return in[a & 3];
        case 8: case 9: return spcMemory[a];
        case 13: case 14: case 15: {
            const int n = (a & 15) - 13;
            _Timer(n,now);
            const uint8_t v = timers[n].out;
            timers[n].out = 0;
            return v;
        }
        default: return 0;                                                          // They can only be written
    }
}

static void _WriteRegister(int a,uint8_t d,int64_t now) {
    if (a < 0xF4 || a > 0xF7) spcMemory[a] = d;                                     // The memory below is written as well (but see in)
    switch (a & 15) {
        case 0: test = d;break;
        case 1:
            for (int i = 0;i < TIMERS;i++) {
                _Timer(i,now);
                if (!(control & (1 << i)) && (d & (1 << i))) timers[i].count = timers[i].out = 0;
            }
            if (d & 0x10) in[0] = in[1] = 0;
            if (d & 0x20) in[2] = in[3] = 0;
            control = d;
            break;
        case 2: dspAddress = d;break;
        case 3: if (!(dspAddress & 0x80)) SPCWriteDSP(dspAddress,d,now);break;
        case 4: case 5: case 6: case 7: out[a & 3] = d;break;
        case 10: case 11: case 12: _Timer((a & 15) - 10,now);timers[(a & 15) - 10].target = d;break;
    }
}

uint8_t SPCPeek(uint16_t a) {
    if ((a & 0xFFF0) != 0xF0) return spcMemory[a];
    return (a >= 0xF4 && a <= 0xF7) ? in[a & 3] : (a >= 0xFD) ? timers[a - 0xFD].out : spcMemory[a];
}

uint8_t SPCPortRead(int n) { return out[n & 3]; }
void SPCPortWrite(int n,uint8_t data) { in[n & 3] = data; }

// *******************************************************************************************
//
//                                      Starting up
//
// *******************************************************************************************

/**
 * @brief      The next of what the start-up program does. The main processor may write a byte and its number at once, and the
 *             number gets here first, so (as the real one does) this sees the number and reads the byte a few cycles after.
 *
 * @return     Cycles that it takes, about
 */
static int _Boot(void) {
    static uint8_t next;                                                            // The number of the byte it expects
    uint8_t *const m = spcMemory;
    switch (bootAt) {
        case BOOT_START:
            if (spc.pc < 0xFFC9) { spc.sp = 0xEF;memset(m,0,0xF0); }                // (Some come in after this)
            out[0] = 0xAA;out[1] = 0xBB;bootAt = BOOT_READY;
            return 2 + 2 + 240 * 10;
        case BOOT_READY:
            if (in[0] == 0xCC) bootAt = BOOT_ADDRESS;
            return 8;
        case BOOT_ADDRESS:                                                          // Where to
            m[0] = in[2];m[1] = in[3];bootAt = BOOT_HOW;
            return 10;
        case BOOT_HOW:                                                              // and whether to run it
            out[0] = in[0];
            if (in[1] != 0) { bootAt = BOOT_FIRST;return 14; }
            spc.a = spc.x = spc.y = 0;spc.psw = (spc.psw & SPC_P) | SPC_Z;
            spc.pc = m[0] | (m[1] << 8);bootAt = BOOT_START;
            return 17;
        case BOOT_FIRST:
            if (in[0] == 0) { bootAt = BOOT_DATA;next = 0; }
            return 5;
        case BOOT_DATA:
            if (in[0] == next) { bootAt = BOOT_BYTE;return 6; }
            if ((int8_t)(in[0] - next) > 0) bootAt = BOOT_ADDRESS;
            return 10;
        case BOOT_BYTE:
            m[(uint16_t)((m[0] | (m[1] << 8)) + next)] = in[1];
            out[0] = next++;bootAt = BOOT_DATA;
            if (next == 0) m[1]++;
            return 17;
    }
    return 2;
}

// *******************************************************************************************
//
//                                      Its instructions
//
// *******************************************************************************************

static const uint8_t cycles[256] = {
    2,8,4,5,3,4,3,6,2,6,5,4,5,4,6,8,    2,8,4,5,4,5,5,6,5,5,6,5,2,2,4,6,
    2,8,4,5,3,4,3,6,2,6,5,4,5,4,5,4,    2,8,4,5,4,5,5,6,5,5,6,5,2,2,3,8,
    2,8,4,5,3,4,3,6,2,6,4,4,5,4,6,6,    2,8,4,5,4,5,5,6,5,5,4,5,2,2,4,3,
    2,8,4,5,3,4,3,6,2,6,4,4,5,4,5,5,    2,8,4,5,4,5,5,6,5,5,5,5,2,2,3,6,
    2,8,4,5,3,4,3,6,2,6,5,4,5,2,4,5,    2,8,4,5,4,5,5,6,5,5,5,5,2,2,12,5,
    3,8,4,5,3,4,3,6,2,6,4,4,5,2,4,4,    2,8,4,5,4,5,5,6,5,5,5,5,2,2,3,4,
    3,8,4,5,4,5,4,7,2,5,6,4,5,2,4,9,    2,8,4,5,5,6,6,7,4,5,5,5,2,2,6,3,
    2,8,4,5,3,4,3,6,2,4,5,3,4,3,4,3,    2,8,4,5,4,5,5,6,3,4,5,4,2,2,4,3
};

typedef uint16_t __attribute__((aligned(1),may_alias)) ANY16;                       // (The hosts are little endian.)

#define LIKELY(x)       __builtin_expect(!!(x),1)
#define UNLIKELY(x)     __builtin_expect(!!(x),0)
#define NOW             (spc.now - left)
#ifndef IS_REGISTER                                                                 // (Its test has none.)
#define IS_REGISTER(a)  UNLIKELY(((a) & 0xFFF0) == 0xF0)
#endif
#define READ(v,ad)      { const uint32_t _r = (ad);if (IS_REGISTER(_r)) v = _ReadRegister(_r,NOW); else v = m[_r]; }
#define WRITE(ad,v)     { const uint32_t _w = (ad);if (IS_REGISTER(_w)) _WriteRegister(_w,(v),NOW); else m[_w] = (v); }
#define B1              (at[1])
#define B2              (at[2])
#define W1              (*(const ANY16 *)(at + 1))
#define WHERE           ((uint32_t)(at - m) & 0xFFFF)
#define NEXT(n)         { at += (n);AGAIN; }
#define AGAIN           { const uint32_t _o = *at;left -= cycles[_o];if (UNLIKELY(left < 0)) { left += cycles[_o];goto out; }goto *ops[_o]; }
#define GOTO(v)         { const uint32_t _t = (v) & 0xFFFF;at = m + _t;if (UNLIKELY(_t >= BOOT)) goto high;AGAIN; }
#define PUSH(v)         { m[0x100 | sp] = (v);sp = (sp - 1) & 0xFF; }
#define PULL(v)         { sp = (sp + 1) & 0xFF;v = m[0x100 | sp]; }
#define FLAGS           ((fN & SPC_N) | ((fV >> 1) & SPC_V) | p | ((fH >> 1) & SPC_H) | (fZ == 0 ? SPC_Z : 0) | fC)
#define SETFLAGS(v)     { const uint32_t _f = (v);fN = _f;fV = _f << 1;fH = _f << 1;fZ = (~_f) & SPC_Z;fC = _f & 1;                         \
                          p = _f & (SPC_P | SPC_B | SPC_I);page = (p & SPC_P) << 3; }
#define NZ(v)           { fZ = fN = (v); }                                          // (v) must be 8 bits
#define NZ16(v)         { const uint32_t _n = (v);fZ = _n;fN = _n >> 8; }

#define D(o)            (page | (o))                                                // In the direct page
#define DX              (page | ((B1 + x) & 0xFF))
#define DY              (page | ((B1 + y) & 0xFF))
#define POINTER(o)      (m[page | ((o) & 0xFF)] | (m[page | (((o) + 1) & 0xFF)] << 8))

#define DO_OR(r,v)      { r |= (v);NZ(r); }
#define DO_AND(r,v)     { r &= (v);NZ(r); }
#define DO_EOR(r,v)     { r ^= (v);NZ(r); }
#define DO_CMP(r,v)     { const uint32_t _c = (r) - (v);fC = (_c >> 31) ^ 1;fZ = fN = _c & 0xFF; }
#define DO_ADC(r,v)     { const uint32_t _m = (v),_s = (r) + _m + fC;fH = (r) ^ _m ^ _s;fV = ((r) ^ _s) & (_m ^ _s);fC = _s >> 8;r = _s & 0xFF;NZ(r); }
#define DO_SBC(r,v)     DO_ADC(r,(v) ^ 0xFF)
#define DO_ASL(r)       { fC = r >> 7;r = (r << 1) & 0xFF;NZ(r); }
#define DO_LSR(r)       { fC = r & 1;r >>= 1;NZ(r); }
#define DO_ROL(r)       { r = (r << 1) | fC;fC = r >> 8;r &= 0xFF;NZ(r); }
#define DO_ROR(r)       { r |= fC << 8;fC = r & 1;r >>= 1;NZ(r); }
#define DO_INC(r)       { r = (r + 1) & 0xFF;NZ(r); }
#define DO_DEC(r)       { r = (r - 1) & 0xFF;NZ(r); }
#define KEEP(ad,r)      WRITE(ad,r)
#define DROP(ad,r)
#define BRANCH(n,test)  { if (test) { left -= 2;const int _by = (int8_t)at[(n) - 1];GOTO(WHERE + (n) + _by); } NEXT(n); }

#define ALU(l,h,DO,STORE)                                                                                                                   \
    L(l,4): READ(v,D(B1));DO(a,v);NEXT(2);          L(h,4): READ(v,DX);DO(a,v);NEXT(2);                                                     \
    L(l,5): READ(v,W1);DO(a,v);NEXT(3);             L(h,5): READ(v,(W1 + x) & 0xFFFF);DO(a,v);NEXT(3);                                      \
    L(l,6): READ(v,D(x));DO(a,v);NEXT(1);           L(h,6): READ(v,(W1 + y) & 0xFFFF);DO(a,v);NEXT(3);                                      \
    L(l,7): READ(v,POINTER(B1 + x));DO(a,v);NEXT(2); L(h,7): READ(v,(POINTER(B1) + y) & 0xFFFF);DO(a,v);NEXT(2);                            \
    L(l,8): DO(a,B1);NEXT(2);                                                                                                               \
    L(h,8): { const uint32_t _d = D(B2),_i = B1;READ(v,_d);DO(v,_i);STORE(_d,v);NEXT(3); }                                                  \
    L(l,9): { const uint32_t _d = D(B2);uint32_t _i;READ(_i,D(B1));READ(v,_d);DO(v,_i);STORE(_d,v);NEXT(3); }                               \
    L(h,9): { uint32_t _i;READ(_i,D(y));READ(v,D(x));DO(v,_i);STORE(D(x),v);NEXT(1); }
#define CHANGE(l,h,DO)                                                                                                                      \
    L(l,B): READ(v,D(B1));DO(v);WRITE(D(B1),v);NEXT(2); L(h,B): READ(v,DX);DO(v);WRITE(DX,v);NEXT(2);                                       \
    L(l,C): READ(v,W1);DO(v);WRITE(W1,v);NEXT(3);
#define BITS(l,h,n)                                                                                                                         \
    L(l,2): READ(v,D(B1));v |= 1 << (n);WRITE(D(B1),v);NEXT(2); L(h,2): READ(v,D(B1));v &= ~(1 << (n));WRITE(D(B1),v);NEXT(2);              \
    L(l,3): READ(v,D(B1));BRANCH(3,v & (1 << (n))); L(h,3): READ(v,D(B1));BRANCH(3,!(v & (1 << (n))));
#define CALL(to,n)      { const uint32_t _to = (to),_from = WHERE + (n);PUSH((_from >> 8) & 0xFF);PUSH(_from & 0xFF);GOTO(_to); }
#define TCALL(l,n)      L(l,1): CALL(*(const ANY16 *)(m + 0xFFDE - (n) * 2),1);
#define WORD(v,o)       { uint32_t _l,_h;READ(_l,D(o));READ(_h,D(((o) + 1) & 0xFF));v = _l | (_h << 8); }
#define BIT(v)          { READ(v,W1 & 0x1FFF);v = (v >> (W1 >> 13)) & 1; }

static void _Run(void) {                                                            // (Not in internal memory on the board : it is big, and slow enough)
    #define N(h,l)      &&L##h##l
    #define L(h,l)      L##h##l
    #define ROW(h)      N(h,0),N(h,1),N(h,2),N(h,3),N(h,4),N(h,5),N(h,6),N(h,7),N(h,8),N(h,9),N(h,A),N(h,B),N(h,C),N(h,D),N(h,E),N(h,F)
    static const void *const ops[256] = { ROW(0),ROW(1),ROW(2),ROW(3),ROW(4),ROW(5),ROW(6),ROW(7),ROW(8),ROW(9),ROW(A),ROW(B),ROW(C),ROW(D),ROW(E),ROW(F) };
    uint8_t *const m = spcMemory;
    uint32_t a = spc.a,x = spc.x,y = spc.y,sp = spc.sp,p,page,fN,fZ,fC,fV,fH,v;
    const uint8_t *at;
    int left = spc.left;
    SETFLAGS(spc.psw);
    if (spc.stopped) { spc.left = 0;return; }
    GOTO(spc.pc);

high:                                                                               // The start-up program, if it is there
    if (!(control & 0x80)) AGAIN;
    spc.a = a;spc.x = x;spc.y = y;spc.sp = sp;spc.psw = FLAGS;spc.pc = WHERE;
    while (left > 0) {
        left -= _Boot();
        if (spc.pc < BOOT) { a = spc.a;x = spc.x;y = spc.y;sp = spc.sp;SETFLAGS(spc.psw);GOTO(spc.pc); }
    }
    sp = spc.sp;at = m + spc.pc;
out:
    spc.a = a;spc.x = x;spc.y = y;spc.sp = sp;spc.psw = FLAGS;spc.pc = WHERE;spc.left = left;
    return;

    ALU(0,1,DO_OR,KEEP)
    ALU(2,3,DO_AND,KEEP)
    ALU(4,5,DO_EOR,KEEP)
    ALU(6,7,DO_CMP,DROP)
    ALU(8,9,DO_ADC,KEEP)
    ALU(A,B,DO_SBC,KEEP)
    CHANGE(0,1,DO_ASL)
    CHANGE(2,3,DO_ROL)
    CHANGE(4,5,DO_LSR)
    CHANGE(6,7,DO_ROR)
    CHANGE(8,9,DO_DEC)
    CHANGE(A,B,DO_INC)
    BITS(0,1,0) BITS(2,3,1) BITS(4,5,2) BITS(6,7,3) BITS(8,9,4) BITS(A,B,5) BITS(C,D,6) BITS(E,F,7)
    TCALL(0,0) TCALL(1,1) TCALL(2,2) TCALL(3,3) TCALL(4,4) TCALL(5,5) TCALL(6,6) TCALL(7,7)
    TCALL(8,8) TCALL(9,9) TCALL(A,10) TCALL(B,11) TCALL(C,12) TCALL(D,13) TCALL(E,14) TCALL(F,15)

    L(1,0): BRANCH(2,!(fN & 0x80));                 L(3,0): BRANCH(2,fN & 0x80);
    L(5,0): BRANCH(2,!(fV & 0x80));                 L(7,0): BRANCH(2,fV & 0x80);
    L(9,0): BRANCH(2,fC == 0);                      L(B,0): BRANCH(2,fC != 0);
    L(D,0): BRANCH(2,fZ != 0);                      L(F,0): BRANCH(2,fZ == 0);
    L(2,F): left += 2;BRANCH(2,true);
    L(2,E): READ(v,D(B1));BRANCH(3,v != a);         L(D,E): READ(v,DX);BRANCH(3,v != a);            // cbne
    L(6,E): READ(v,D(B1));v = (v - 1) & 0xFF;WRITE(D(B1),v);BRANCH(3,v != 0);                       // dbnz
    L(F,E): y = (y - 1) & 0xFF;BRANCH(2,y != 0);

    L(C,4): WRITE(D(B1),a);NEXT(2);                 L(D,4): WRITE(DX,a);NEXT(2);                    // mov, to memory
    L(C,5): WRITE(W1,a);NEXT(3);                    L(D,5): WRITE((W1 + x) & 0xFFFF,a);NEXT(3);
    L(C,6): WRITE(D(x),a);NEXT(1);                  L(D,6): WRITE((W1 + y) & 0xFFFF,a);NEXT(3);
    L(C,7): WRITE(POINTER(B1 + x),a);NEXT(2);       L(D,7): WRITE((POINTER(B1) + y) & 0xFFFF,a);NEXT(2);
    L(D,8): WRITE(D(B1),x);NEXT(2);                 L(C,9): WRITE(W1,x);NEXT(3);
    L(D,9): WRITE(DY,x);NEXT(2);                    L(C,B): WRITE(D(B1),y);NEXT(2);
    L(D,B): WRITE(DX,y);NEXT(2);                    L(C,C): WRITE(W1,y);NEXT(3);
    L(A,F): WRITE(D(x),a);x = (x + 1) & 0xFF;NEXT(1);
    L(8,F): WRITE(D(B2),B1);NEXT(3);                L(F,A): READ(v,D(B1));WRITE(D(B2),v);NEXT(3);

    L(E,4): READ(a,D(B1));NZ(a);NEXT(2);            L(F,4): READ(a,DX);NZ(a);NEXT(2);               // and from it
    L(E,5): READ(a,W1);NZ(a);NEXT(3);               L(F,5): READ(a,(W1 + x) & 0xFFFF);NZ(a);NEXT(3);
    L(E,6): READ(a,D(x));NZ(a);NEXT(1);             L(F,6): READ(a,(W1 + y) & 0xFFFF);NZ(a);NEXT(3);
    L(E,7): READ(a,POINTER(B1 + x));NZ(a);NEXT(2);  L(F,7): {
        const uint32_t _f = (POINTER(B1) + y) & 0xFFFF;                             // (Some look up where the start-up program is.)
        if (UNLIKELY(_f >= 0xFFFE) && (control & 0x80)) a = (_f & 1) ? BOOT >> 8 : BOOT & 0xFF; else READ(a,_f);
        NZ(a);NEXT(2);
    }
    L(F,8): READ(x,D(B1));NZ(x);NEXT(2);            L(E,9): READ(x,W1);NZ(x);NEXT(3);
    L(F,9): READ(x,DY);NZ(x);NEXT(2);               L(E,B): READ(y,D(B1));NZ(y);NEXT(2);
    L(F,B): READ(y,DX);NZ(y);NEXT(2);               L(E,C): READ(y,W1);NZ(y);NEXT(3);
    L(B,F): READ(a,D(x));x = (x + 1) & 0xFF;NZ(a);NEXT(1);
    L(E,8): a = B1;NZ(a);NEXT(2);                   L(C,D): x = B1;NZ(x);NEXT(2);
    L(8,D): y = B1;NZ(y);NEXT(2);

    L(5,D): x = a;NZ(x);NEXT(1);                    L(7,D): a = x;NZ(a);NEXT(1);
    L(9,D): x = sp;NZ(x);NEXT(1);                   L(B,D): sp = x;NEXT(1);
    L(D,D): a = y;NZ(a);NEXT(1);                    L(F,D): y = a;NZ(y);NEXT(1);

    L(C,8): DO_CMP(x,B1);NEXT(2);                   L(1,E): READ(v,W1);DO_CMP(x,v);NEXT(3);
    L(3,E): READ(v,D(B1));DO_CMP(x,v);NEXT(2);      L(A,D): DO_CMP(y,B1);NEXT(2);
    L(5,E): READ(v,W1);DO_CMP(y,v);NEXT(3);         L(7,E): READ(v,D(B1));DO_CMP(y,v);NEXT(2);

    L(1,C): DO_ASL(a);NEXT(1);                      L(3,C): DO_ROL(a);NEXT(1);
    L(5,C): DO_LSR(a);NEXT(1);                      L(7,C): DO_ROR(a);NEXT(1);
    L(9,C): DO_DEC(a);NEXT(1);                      L(B,C): DO_INC(a);NEXT(1);
    L(D,C): DO_DEC(y);NEXT(1);                      L(F,C): DO_INC(y);NEXT(1);
    L(1,D): DO_DEC(x);NEXT(1);                      L(3,D): DO_INC(x);NEXT(1);

    L(0,D): PUSH(FLAGS);NEXT(1);                    L(2,D): PUSH(a);NEXT(1);
    L(4,D): PUSH(x);NEXT(1);                        L(6,D): PUSH(y);NEXT(1);
    L(8,E): PULL(v);SETFLAGS(v);NEXT(1);            L(A,E): PULL(a);NEXT(1);
    L(C,E): PULL(x);NEXT(1);                        L(E,E): PULL(y);NEXT(1);

    L(3,F): CALL(W1,3);                             L(4,F): CALL(0xFF00 | B1,2);
    L(6,F): { uint32_t _h;PULL(v);PULL(_h);GOTO(v | (_h << 8)); }
    L(7,F): { uint32_t _h;PULL(v);SETFLAGS(v);PULL(v);PULL(_h);GOTO(v | (_h << 8)); }
    L(5,F): GOTO(W1);
    L(1,F): { const uint32_t _f = W1 + x;uint32_t _h;if (UNLIKELY(_f == 0xFFFE) && (control & 0x80)) GOTO(BOOT); // (Start again)
              READ(v,_f & 0xFFFF);READ(_h,(_f + 1) & 0xFFFF);GOTO(v | (_h << 8)); }
    L(0,F): {                                                                                       // brk
        const uint32_t _from = WHERE + 1;
        PUSH((_from >> 8) & 0xFF);PUSH(_from & 0xFF);PUSH(FLAGS);p = (p | SPC_B) & ~SPC_I;
        GOTO(*(const ANY16 *)(m + 0xFFDE));
    }

    L(B,A): WORD(v,B1);a = v & 0xFF;y = v >> 8;NZ16(v);NEXT(2);                                     // movw, and so on
    L(D,A): WRITE(D(B1),a);WRITE(D((B1 + 1) & 0xFF),y);NEXT(2);
    L(1,A): WORD(v,B1);v = (v - 1) & 0xFFFF;WRITE(D(B1),v & 0xFF);WRITE(D((B1 + 1) & 0xFF),v >> 8);NZ16(v);NEXT(2);
    L(3,A): WORD(v,B1);v = (v + 1) & 0xFFFF;WRITE(D(B1),v & 0xFF);WRITE(D((B1 + 1) & 0xFF),v >> 8);NZ16(v);NEXT(2);
    L(5,A): { WORD(v,B1);const uint32_t _r = (a | (y << 8)) - v;fC = (_r >> 31) ^ 1;NZ16(_r & 0xFFFF);NEXT(2); }
    L(7,A): {
        WORD(v,B1);const uint32_t _q = a | (y << 8),_r = _q + v;
        fC = _r >> 16;fH = (_q ^ v ^ _r) >> 8;fV = ((_q ^ _r) & (v ^ _r)) >> 8;a = _r & 0xFF;y = (_r >> 8) & 0xFF;NZ16(_r & 0xFFFF);NEXT(2);
    }
    L(9,A): {
        WORD(v,B1);v ^= 0xFFFF;const uint32_t _q = a | (y << 8),_r = _q + v + 1;
        fC = _r >> 16;fH = (_q ^ v ^ _r) >> 8;fV = ((_q ^ _r) & (v ^ _r)) >> 8;a = _r & 0xFF;y = (_r >> 8) & 0xFF;NZ16(_r & 0xFFFF);NEXT(2);
    }

    L(0,A): BIT(v);fC |= v;NEXT(3);                 L(2,A): BIT(v);fC |= v ^ 1;NEXT(3);             // Single bits
    L(4,A): BIT(v);fC &= v;NEXT(3);                 L(6,A): BIT(v);fC &= v ^ 1;NEXT(3);
    L(8,A): BIT(v);fC ^= v;NEXT(3);                 L(A,A): BIT(v);fC = v;NEXT(3);
    L(C,A): { const uint32_t _b = 1 << (W1 >> 13);READ(v,W1 & 0x1FFF);v = fC ? (v | _b) : (v & ~_b);WRITE(W1 & 0x1FFF,v);NEXT(3); }
    L(E,A): READ(v,W1 & 0x1FFF);v ^= 1 << (W1 >> 13);WRITE(W1 & 0x1FFF,v);NEXT(3);
    L(0,E): READ(v,W1);NZ((a - v) & 0xFF);WRITE(W1,v | a);NEXT(3);
    L(4,E): READ(v,W1);NZ((a - v) & 0xFF);WRITE(W1,v & ~a);NEXT(3);

    L(C,F): v = y * a;a = v & 0xFF;y = v >> 8;NZ(y);NEXT(1);                                        // mul
    L(9,E): {                                                                                       // div : with an answer over 511 it isn't right, but
        const uint32_t _q = a | (y << 8);                                                           // is always wrong in the same way
        fV = (y >= x) ? 0x80 : 0;fH = ((y & 15) >= (x & 15)) ? 0x10 : 0;
        if (y < (x << 1)) { a = (_q / (x ? x : 1));y = _q % (x ? x : 1); }
        else { a = 255 - (_q - (x << 9)) / (256 - x);y = x + (_q - (x << 9)) % (256 - x); }
        a &= 0xFF;y &= 0xFF;NZ(a);NEXT(1);
    }
    L(D,F):                                                                                         // daa, das
        if (fC || a > 0x99) { a += 0x60;fC = 1; }
        if ((fH & 0x10) || (a & 15) > 9) a += 6;
        a &= 0xFF;NZ(a);NEXT(1);
    L(B,E):
        if (!fC || a > 0x99) { a -= 0x60;fC = 0; }
        if (!(fH & 0x10) || (a & 15) > 9) a -= 6;
        a &= 0xFF;NZ(a);NEXT(1);
    L(9,F): a = ((a >> 4) | (a << 4)) & 0xFF;NZ(a);NEXT(1);

    L(0,0): NEXT(1);                                L(2,0): p &= ~SPC_P;page = 0;NEXT(1);
    L(4,0): p |= SPC_P;page = 0x100;NEXT(1);        L(6,0): fC = 0;NEXT(1);
    L(8,0): fC = 1;NEXT(1);                         L(A,0): p |= SPC_I;NEXT(1);
    L(C,0): p &= ~SPC_I;NEXT(1);                    L(E,0): fV = fH = 0;NEXT(1);
    L(E,D): fC ^= 1;NEXT(1);
    L(E,F): L(F,F): at++;spc.stopped = true;left = 0;goto out;
}

// *******************************************************************************************
//
//                                          Running it
//
// *******************************************************************************************

/**
 * @brief      Take its memory. On the board that is in the PSRAM : it uses little of it at a time, so the cache is enough. The picture
 *             needs the internal RAM much more.
 */
bool SPCInitialise(void) {
    if (spcMemory != NULL) return true;
    #ifdef RUNTIME
    spcMemory = calloc(1,0x10000 + 4);
    #else
    spcMemory = heap_caps_calloc(1,0x10000 + 4,MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    #endif
    return spcMemory != NULL;
}

void SPCReset(void) {
    const int64_t now = spc.now;
    memset(&spc,0,sizeof(spc));
    spc.now = now;spc.sp = 0xEF;spc.psw = SPC_Z;spc.pc = BOOT;bootAt = BOOT_START;
    control = 0xB0;test = 0x0A;dspAddress = 0;
    memset(in,0,4);memset(out,0,sizeof(out));
    for (int i = 0;i < TIMERS;i++) { timers[i].target = timers[i].count = timers[i].out = 0;timers[i].at = now;timers[i].shift = (i == 2) ? 4 : 7; }
}

int spcBreaks[2] = { -1,-1 },spcSteps = 0;
bool spcHeld = false;
#define isWatched       (spcHeld || spcSteps != 0 || spcBreaks[0] >= 0 || spcBreaks[1] >= 0)
#define ONE             ((spc.pc >= BOOT && (control & 0x80)) ? 1 : cycles[spcMemory[spc.pc]]) // The least time that an instruction is done in

static void __attribute__((noinline)) _RunWatched(void) {
    while (!spcHeld && !spc.stopped && spc.left >= ONE) {
        const int rest = spc.left - ONE;
        spc.left -= rest;_Run();spc.left += rest;
        if (spcSteps != 0 && --spcSteps == 0) spcHeld = true;
        if (spc.pc == spcBreaks[0] || spc.pc == spcBreaks[1]) { spcHeld = true;spcSteps = 0; }
    }
}

/**
 * @brief      Run it to a time, or a little less : what doesn't finish by then is done the next time.
 */
void SPCRunTo(int64_t time) {
    if (time <= spc.now) return;
    spc.left += (int)(time - spc.now);spc.now = time;
    if (UNLIKELY(isWatched)) _RunWatched(); else if (spc.left > 0) _Run();
}

void SPCStep(void) { SPCRunTo(spc.now - spc.left + ONE); }
