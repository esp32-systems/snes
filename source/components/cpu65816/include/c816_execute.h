// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      c816_execute.h
//      Purpose :   WDC 65C816 processor : running it. The machine includes this, so that its memory is built in.
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      Before it :
//          C816_NAME(x)                    Puts the processor's name on x : there can be two
//          C816_READS, C816_WRITES         Its pages (C816PAGE[]). Every page that has code must be in C816_READS
//          C816_READ_AT(c,a)               Functions, for what isn't in the pages. They take the time from c->left, and may
//          C816_WRITE_AT(c,a,v)            call C816Look()
//          C816_LOW, C816_LOW_SIZE         The memory from 0, and how much, at least : the direct page and stack are quicker there
//          C816_LOW_COST                   Its cost for a byte
//          C816_INTERNAL                   The cost of a cycle that uses no memory
//          C816_CODE_BASE(a)               Perhaps : where code is that isn't in the pages, less a. 0 if it isn't
//          C816_VECTOR(v,a)                Perhaps : how to get a vector
//          C816_FAST, C816_SLOW            What to put before a function : what has to be quick, and what hasn't
//      Then C816_NAME(Execute)(c) runs it until c->left is 0 or less.
//
//      How it is quick :
//          The program counter is a pointer, "at". code is what to take from it for the 24 bit address. Only a jump asks where the
//          memory is, so code can't run on from one kind of memory to another.
//          There is a table of the 256 instructions for each of the four sizes of A and X, so an instruction doesn't ask. Those
//          that aren't different are in all four.
//          N, Z, V and C are kept as the results that they come from : fN and fV have them in bit 15, fZ is 0 for Z.
//          With an 8 bit A, B is apart in bh. (It is 0 otherwise, so a | bh is always all of it.)
//      Emulation mode is a second copy, compiled with EMU, that isn't quick : it is only used to start.
//

#include <stddef.h>
#include "cpu65816.h"
#include "c816_table.h"

typedef uint16_t __attribute__((aligned(1),may_alias)) C816ANY16;                   // At any address. (The hosts are little endian.)

#ifndef C816_ONCE
#define C816_ONCE

static __attribute__((noinline)) uint32_t _C816DecimalAdd(uint32_t a,uint32_t m,uint32_t *carry,uint32_t *v,int digits) {
    uint32_t r = 0,c = *carry;
    const int top = digits * 4;
    for (int i = 0;i < top;i += 4) {
        uint32_t t = ((a >> i) & 15) + ((m >> i) & 15) + c;
        if (i == top - 4) *v = (~(a ^ m) & (a ^ (r | (t << i)))) << (16 - top);     // V is from before the last digit is put right
        if (t > 9) t += 6;
        c = t > 15;r |= (t & 15) << i;
    }
    *carry = c;
    return r;
}

static __attribute__((noinline)) uint32_t _C816DecimalSubtract(uint32_t a,uint32_t m,uint32_t *carry,uint32_t *v,int digits) {
    uint32_t r = 0,c = *carry;
    const int top = digits * 4;
    for (int i = 0;i < top;i += 4) {
        int t = (int)((a >> i) & 15) - (int)((m >> i) & 15) - (int)(1 - c);
        if (i == top - 4) *v = ((a ^ m) & (a ^ (r | ((uint32_t)t << i)))) << (16 - top);
        c = t >= 0;
        if (t < 0) t -= 6;
        r |= (t & 15) << i;
    }
    *carry = c;
    return r;
}

#define LIKELY(x)       __builtin_expect(!!(x),1)
#define UNLIKELY(x)     __builtin_expect(!!(x),0)
#define IN              (C816_INTERNAL)
#define PAGE_LAST       ((1 << C816_PAGE_BITS) - 1)

//
//      The program
//
#define WHERE           ((uint32_t)((uintptr_t)at - code) & 0xFFFF)
#define B1              (at[1])
#define B2              (*(const C816ANY16 *)(at + 1))
#define B3              ((uint32_t)at[1] | ((uint32_t)*(const C816ANY16 *)(at + 2) << 8))
#define USE(n,i)        { left -= (n) * fetch + (i) * IN; }                         // Its bytes, and cycles without memory
#define GOTO(full)      { const uint32_t goto_to = (full);const C816PAGE *goto_g = &C816_READS[goto_to >> C816_PAGE_BITS];                              \
                          code = goto_g->base;fetch = goto_g->cost;if (UNLIKELY(code == 0)) code = C816_NAME(Nowhere)(goto_to);at = (const uint8_t *)(code + goto_to); }
#define SETPC(v)        GOTO(pbr | ((v) & 0xFFFF))
#define NEXT(n)         { at += (n);AGAIN; }
#define AGAIN           { if (UNLIKELY(left <= 0)) goto look;goto *ops[*at]; }

//
//      Memory. x8, x16 : a byte, and two. The far ones are functions, and rare.
//
#define OUT             { c->left = left;c->at = at; }
#define BACK            { left = c->left; }
#define RD8(v,ad)       { const uint32_t rd8_a = (ad);const C816PAGE *rd8_p = &C816_READS[rd8_a >> C816_PAGE_BITS];                                  \
                          if (LIKELY(rd8_p->base != 0)) { v = *(const uint8_t *)(rd8_p->base + rd8_a);left -= rd8_p->cost; }                            \
                          else { OUT;v = C816_READ_AT(c,rd8_a & 0xFFFFFF);BACK; } }
#define RD16(v,ad)      { const uint32_t rd16_a = (ad);const C816PAGE *rd16_p = &C816_READS[rd16_a >> C816_PAGE_BITS];                                  \
                          if (LIKELY(rd16_p->base != 0 && (rd16_a & PAGE_LAST) != PAGE_LAST)) { v = *(const C816ANY16 *)(rd16_p->base + rd16_a);left -= rd16_p->cost * 2; } \
                          else { OUT;v = C816_NAME(FarRead)(c,rd16_a,0xFFFFFF);BACK; } }
#define WR8(ad,v)       { const uint32_t wr8_a = (ad);const C816PAGE *wr8_p = &C816_WRITES[wr8_a >> C816_PAGE_BITS];                                 \
                          if (LIKELY(wr8_p->base != 0)) { *(uint8_t *)(wr8_p->base + wr8_a) = (v);left -= wr8_p->cost; }                                \
                          else { OUT;C816_WRITE_AT(c,wr8_a & 0xFFFFFF,(uint8_t)(v));BACK; } }
#define WR16(ad,v)      { const uint32_t wr16_a = (ad);const C816PAGE *wr16_p = &C816_WRITES[wr16_a >> C816_PAGE_BITS];                                 \
                          if (LIKELY(wr16_p->base != 0 && (wr16_a & PAGE_LAST) != PAGE_LAST)) { *(C816ANY16 *)(wr16_p->base + wr16_a) = (v);left -= wr16_p->cost * 2; } \
                          else { OUT;C816_NAME(FarWrite)(c,wr16_a,(v),0xFFFFFF);BACK; } }
//
//      In bank 0, for the direct page and the stack
//
#define LOW8(v,ad)      { const uint32_t low8_a = (ad);if (LIKELY(low8_a < C816_LOW_SIZE)) { v = C816_LOW[low8_a];left -= C816_LOW_COST; }              \
                          else { OUT;v = C816_NAME(FarRead8)(c,low8_a & 0xFFFF);BACK; } }
#define LOW16(v,ad)     { const uint32_t low16_a = (ad);if (LIKELY(low16_a < C816_LOW_SIZE - 1)) { v = *(const C816ANY16 *)(C816_LOW + low16_a);left -= C816_LOW_COST * 2; } \
                          else { OUT;v = C816_NAME(FarRead)(c,low16_a & 0xFFFF,0xFFFF);BACK; } }
#define LOWW8(ad,v)     { const uint32_t loww8_a = (ad);if (LIKELY(loww8_a < C816_LOW_SIZE)) { C816_LOW[loww8_a] = (v);left -= C816_LOW_COST; }            \
                          else { OUT;C816_NAME(FarWrite8)(c,loww8_a & 0xFFFF,(v));BACK; } }
#define LOWW16(ad,v)    { const uint32_t loww16_a = (ad);if (LIKELY(loww16_a < C816_LOW_SIZE - 1)) { *(C816ANY16 *)(C816_LOW + loww16_a) = (v);left -= C816_LOW_COST * 2; } \
                          else { OUT;C816_NAME(FarWrite)(c,loww16_a & 0xFFFF,(v),0xFFFF);BACK; } }
//
//      The stack. In emulation mode it stays in page 1, but for the 65C816's own instructions ("N" for new), which put it back after.
//
#define PUSH8(v)        { LOWW8(sp,(v));sp = EMU ? (0x100 | ((sp - 1) & 0xFF)) : ((sp - 1) & 0xFFFF); }
#define PULL8(v)        { sp = EMU ? (0x100 | ((sp + 1) & 0xFF)) : ((sp + 1) & 0xFFFF);LOW8(v,sp); }
#define PUSHN8(v)       { LOWW8(sp,(v));sp = (sp - 1) & 0xFFFF; }
#define PULLN8(v)       { sp = (sp + 1) & 0xFFFF;LOW8(v,sp); }
#define PUSHN16(v)      { const uint32_t pushn16_w = (v);if (!EMU && LIKELY(sp - 1 < C816_LOW_SIZE - 1)) { *(C816ANY16 *)(C816_LOW + sp - 1) = pushn16_w;left -= C816_LOW_COST * 2;sp -= 2; } \
                          else { PUSHN8(pushn16_w >> 8);PUSHN8(pushn16_w & 0xFF); } }
#define PULLN16(v)      { if (!EMU && LIKELY(sp < C816_LOW_SIZE - 2)) { v = *(const C816ANY16 *)(C816_LOW + sp + 1);left -= C816_LOW_COST * 2;sp += 2; } \
                          else { uint32_t pulln16_l,pulln16_h;PULLN8(pulln16_l);PULLN8(pulln16_h);v = pulln16_l | (pulln16_h << 8); } }
#define PUSH16(v)       { if (EMU) { const uint32_t push16_x = (v);PUSH8(push16_x >> 8);PUSH8(push16_x & 0xFF); } else PUSHN16(v); }
#define PULL16(v)       { if (EMU) { uint32_t pull16_m,pull16_n;PULL8(pull16_m);PULL8(pull16_n);v = pull16_m | (pull16_n << 8); } else PULLN16(v); }
#define NEWDONE         { if (EMU) sp = 0x100 | (sp & 0xFF); }

//
//      Flags
//
#define FLAGS           (((fN >> 8) & C816_P_N) | ((fV >> 9) & C816_P_V) | p | (fZ == 0 ? C816_P_Z : 0) | fC)
#define SETFLAGS(v)     { const uint32_t setflags_f = (v);fN = setflags_f << 8;fV = setflags_f << 9;fZ = (~setflags_f) & C816_P_Z;fC = setflags_f & 1;                              \
                          p = setflags_f & (C816_P_M | C816_P_X | C816_P_D | C816_P_I);if (EMU) p |= C816_P_M | C816_P_X;SIZES; }
//
//      The sizes have changed, perhaps
//
#define SIZES           { const uint32_t sizes_w = a | bh;if (p & C816_P_M) { a = sizes_w & 0xFF;bh = sizes_w & 0xFF00; } else { a = sizes_w;bh = 0; }          \
                          if (p & C816_P_X) { x &= 0xFF;y &= 0xFF; }                                                                        \
                          wide = (~p & C816_P_X) << 4;ops = OPS; }
#define NZ8(v)          { fZ = (v);fN = fZ << 8; }                                  // (v) must be no more than its size
#define NZ16(v)         { fZ = fN = (v); }

//
//      Where the data is : each sets ea, and takes the time of its instruction's bytes.
//
#define DL              { if (UNLIKELY(d & 0xFF)) left -= IN; }
#define DPX(i)          (EMU && (d & 0xFF) == 0 ? (d | ((B1 + (i)) & 0xFF)) : d + B1 + (i))
#define POINTER(v,at_)  { const uint32_t pointer_q = (at_);if (EMU && (d & 0xFF) == 0) { uint32_t pointer_l,pointer_h;LOW8(pointer_l,pointer_q);LOW8(pointer_h,d | ((pointer_q + 1) & 0xFF));v = pointer_l | (pointer_h << 8); } \
                          else LOW16(v,pointer_q); }
#define M_DP            { USE(2,0);DL;ea = d + B1; }
#define M_DPX           { USE(2,1);DL;ea = DPX(x); }
#define M_DPY           { USE(2,1);DL;ea = DPX(y); }
#define M_DPI           { USE(2,0);DL;POINTER(ea,DPX(0));ea |= dbr; }
#define M_DPXI          { USE(2,1);DL;POINTER(ea,DPX(x));ea |= dbr; }
#define CROSS(b,i)      { if ((((b) & 0xFF) + (i)) & 0xFF00) left -= IN; else if (wide) left -= IN; }
#define M_DPIY          { USE(2,0);DL;POINTER(ea,DPX(0));CROSS(ea,y);ea = (ea | dbr) + y; }
#define M_DPIYW         { USE(2,1);DL;POINTER(ea,DPX(0));ea = (ea | dbr) + y; }
#define M_DPIL          { USE(2,0);DL;uint32_t mdpil_h;const uint32_t mdpil_d = d + B1;LOW16(ea,mdpil_d);LOW8(mdpil_h,mdpil_d + 2);ea |= mdpil_h << 16; }
#define M_DPILY         { M_DPIL;ea += y; }
#define M_ABS           { USE(3,0);ea = dbr | B2; }
#define M_ABSX          { USE(3,0);ea = B2;CROSS(ea,x);ea = (ea | dbr) + x; }
#define M_ABSY          { USE(3,0);ea = B2;CROSS(ea,y);ea = (ea | dbr) + y; }
#define M_ABSXW         { USE(3,1);ea = (dbr | B2) + x; }
#define M_ABSYW         { USE(3,1);ea = (dbr | B2) + y; }
#define M_LONG          { USE(4,0);ea = B3; }
#define M_LONGX         { USE(4,0);ea = B3 + x; }
#define M_SR            { USE(2,1);ea = sp + B1; }
#define M_SRIY          { USE(2,2);LOW16(ea,sp + B1);ea = (ea | dbr) + y; }

//
//      Arithmetic, on v. TOP is its sign bit's place, and MASK its size.
//
#define SBITS           (M8 ? 8 : 16)
#define MASKM           (M8 ? 0xFF : 0xFFFF)
#define NZM(v)          { if (M8) NZ8(v) else NZ16(v) }
#define NZX(v)          { if (X8) NZ8(v) else NZ16(v) }
#define SIGNM(v)        ((v) << (16 - SBITS))                                       // The sign to bit 15
#define ORA(v)          { a |= (v);NZM(a); }
#define AND(v)          { a &= (v);NZM(a); }
#define EOR(v)          { a ^= (v);NZM(a); }
#define LDA(v)          { a = (v);NZM(a); }
#define ADDS(v)         { const uint32_t _m = (v),_r = a + _m + fC;fV = SIGNM((a ^ _r) & (_m ^ _r));fC = _r >> SBITS;a = _r & MASKM; }
#define ADC(v)          { if (UNLIKELY(p & C816_P_D)) a = _C816DecimalAdd(a,(v),&fC,&fV,SBITS / 4); else ADDS(v);NZM(a); }
#define SBC(v)          { if (UNLIKELY(p & C816_P_D)) a = _C816DecimalSubtract(a,(v),&fC,&fV,SBITS / 4); else ADDS((v) ^ MASKM);NZM(a); }
#define COMPARE(r,v,m)  { const uint32_t _r = (r) - (v);fC = (_r >> 31) ^ 1;fZ = _r & (m);fN = fZ << ((m) == 0xFF ? 8 : 0); }
#define CMP(v)          COMPARE(a,v,MASKM)
#define BIT(v)          { const uint32_t _v = (v);fN = SIGNM(_v);fV = fN << 1;fZ = _v & a; }
#define ASL             { fC = v >> (SBITS - 1);v = (v << 1) & MASKM;NZM(v); }
#define LSR             { fC = v & 1;v >>= 1;NZM(v); }
#define ROL             { v = (v << 1) | fC;fC = v >> SBITS;v &= MASKM;NZM(v); }
#define ROR             { v |= fC << SBITS;fC = v & 1;v >>= 1;NZM(v); }
#define INC             { v = (v + 1) & MASKM;NZM(v); }
#define DEC             { v = (v - 1) & MASKM;NZM(v); }
#define TSB             { fZ = v & a;v |= a; }
#define TRB             { fZ = v & a;v &= ~a; }

#define BRANCH(test)    { USE(2,0);if (test) { const int _by = (int8_t)B1;                                                                  \
                              if (EMU && (((WHERE + 2) ^ (WHERE + 2 + _by)) & 0xFF00)) left -= IN;                                          \
                              left -= IN;at += _by; } NEXT(2); }

//
//      BRK, COP and the interrupts
//
#define VECTOR(native,emulation,flags) {                                                                                                    \
    if (!EMU) PUSH8(pbr >> 16);                                                                                                             \
    PUSH16(WHERE);PUSH8(flags);                                                                                                             \
    p = (p | C816_P_I) & ~C816_P_D;pbr = 0;                                                                                                 \
    uint32_t vector_v;C816_VECTOR(vector_v,(EMU ? (emulation) : (native)));GOTO(vector_v); }

#endif

#ifndef C816_BUS
#define C816_BUS
/**
 * @brief      What a read of nothing gets : what was last on the data bus. That is the end of the instruction, or of the address
 *             that it read. This is near enough : the bank for a long one, else the address's high byte.
 */
static inline uint32_t _C816Bus(const C816STATE *c,uint32_t a) {
    if (c->at == NULL) return c->bus;
    const uint8_t op = *c->at;
    if ((op & 0x0F) == 0x0F || (op & 0x0F) == 7) return a >> 16;
    if ((op & 0x1F) == 0x19 || (op & 0x1F) == 0x1D || (op & 0x0F) >= 0x0C) return c->at[2];
    return (a >> 8) & 0xFF;
}
#endif

static uint32_t C816_SLOW C816_NAME(FarRead8)(C816STATE *c,uint32_t a) {
    const C816PAGE *p = &C816_READS[a >> C816_PAGE_BITS];
    if (p->base == 0) return C816_READ_AT(c,a);
    c->left -= p->cost;
    return *(const uint8_t *)(p->base + a);
}

static uint32_t C816_SLOW C816_NAME(FarRead)(C816STATE *c,uint32_t a,uint32_t mask) {
    const uint32_t l = C816_NAME(FarRead8)(c,a & mask);
    c->at = NULL;c->bus = l;
    return l | (C816_NAME(FarRead8)(c,(a + 1) & mask) << 8);
}

static void C816_SLOW C816_NAME(FarWrite8)(C816STATE *c,uint32_t a,uint32_t v) {
    const C816PAGE *p = &C816_WRITES[a >> C816_PAGE_BITS];
    if (p->base == 0) { C816_WRITE_AT(c,a,(uint8_t)v);return; }
    c->left -= p->cost;
    *(uint8_t *)(p->base + a) = v;
}

static void C816_SLOW C816_NAME(FarWrite)(C816STATE *c,uint32_t a,uint32_t v,uint32_t mask) {
    C816_NAME(FarWrite8)(c,a & mask,v & 0xFF);C816_NAME(FarWrite8)(c,(a + 1) & mask,v >> 8);
}

/**
 * @brief      Code where there is no memory : usually it is going wrong, and it reads what is left on the bus. But some run a few
 *             bytes in a machine's registers, so the machine may have C816_CODE_AT(address), giving what is there. What is around
 *             where it goes is made each time, as it changes.
 */
#define CODE_AROUND     (32)
static uintptr_t C816_SLOW C816_NAME(Nowhere)(uint32_t to) {
    #ifdef C816_CODE_BASE
    const uintptr_t base = C816_CODE_BASE(to);
    if (base != 0) return base;
    #endif
    static uint8_t *page = NULL;
    if (page == NULL) { page = malloc(0x2000 + 256);if (page == NULL) return (uintptr_t)commonFont - to; }
    #ifdef C816_CODE_AT
    if (C816_CODE_AT(to) >= 0) {
        const int at = to & PAGE_LAST;
        for (int i = (at < CODE_AROUND) ? 0 : at - CODE_AROUND;i < at + CODE_AROUND;i++) page[i] = C816_CODE_AT((to & ~PAGE_LAST) + i);
        return (uintptr_t)page - (to & ~PAGE_LAST);
    }
    #endif
    for (int i = 0;i < 0x2000 + 256;i++) page[i] = (to >> 8) & 0xFF;
    return (uintptr_t)page - (to & ~PAGE_LAST);
}

#ifndef C816_VECTOR
#define C816_VECTOR(v,a) LOW16(v,a)
#endif

#define EMU             0
#define C816_RUN        C816_FAST C816_NAME(RunNative)
#define OPS             (tables[(p >> 4) & 3])
#include "c816_run.h"
#undef EMU
#undef C816_RUN
#undef OPS

#define EMU             1
#define C816_RUN        C816_SLOW C816_NAME(RunEmulation)
#define OPS             (tables[0])
#include "c816_run.h"
#undef EMU
#undef C816_RUN
#undef OPS

static void C816_FAST C816_NAME(Execute)(C816STATE *c) {
    while (c->left > 0 && !c->halt) { if (c->e) C816_NAME(RunEmulation)(c); else C816_NAME(RunNative)(c); }
}

/**
 * @brief      One instruction, or an interrupt
 */
static void C816_SLOW C816_NAME(Step)(C816STATE *c) {
    const int all = c->left;
    if (all <= 0 || c->halt) return;
    c->apart = all - 1;c->left = (c->nmi || (c->irq && !(c->p & C816_P_I))) ? 0 : 1;
    if (c->e) C816_NAME(RunEmulation)(c); else C816_NAME(RunNative)(c);
    c->left += c->apart;c->apart = 0;
}
