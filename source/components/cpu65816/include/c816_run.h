// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      c816_run.h
//      Purpose :   WDC 65C816 processor : running it, in native mode or emulation. c816_execute.h includes this
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

static void C816_RUN(C816STATE *c) {
    #define P_(s,h,l)       s##h##l
    #define P(s,h,l)        P_(s,h,l)
    #define FOR_N(h,l)      &&n_##h##l,
    #define FOR_M0(h,l)     &&m0_##h##l,
    #define FOR_M1(h,l)     &&m1_##h##l,
    #define FOR_X0(h,l)     &&x0_##h##l,
    #define FOR_X1(h,l)     &&x1_##h##l,
    static const void *const tables[][256] = {
        #if !EMU
        { C816_TABLE(FOR_N,FOR_M0,FOR_X0) },{ C816_TABLE(FOR_N,FOR_M0,FOR_X1) },{ C816_TABLE(FOR_N,FOR_M1,FOR_X0) },
        #endif
        { C816_TABLE(FOR_N,FOR_M1,FOR_X1) }
    };
    uint32_t a = c->a,bh = 0,x = c->x,y = c->y,sp = c->s,d = c->d;
    uint32_t dbr = (uint32_t)c->dbr << 16,pbr = (uint32_t)c->pbr << 16;             // Ready to be put with an address
    uint32_t p,fN,fV,fZ,fC,wide;
    uint32_t ea,v;
    const void *const *ops;
    const uint8_t *at;
    uintptr_t code;
    int fetch,left = c->left;

    SETFLAGS(c->p);
    SETPC(c->pc);
    if (UNLIKELY(c->waiting || c->stopped || c->nmi || c->irq)) {                   // (An interrupt may have come just before)
        if (!c->wasHalted || c->waiting) goto look;
        c->kept += left - 1;left = 1;                                               // One in a DMA waits for the instruction after it.
    }
    c->wasHalted = false;
    AGAIN;

look:                                                                               // There is no time left, or it was put by
    c->wasHalted = false;
    left += c->kept;c->kept = 0;
    if (UNLIKELY(c->halt)) goto leave;
    if (c->nmi || c->irq) c->waiting = false;
    if (c->stopped || c->waiting) { if (left > 0) left = 0;goto leave; }
    if (c->nmi) {
        c->nmi = false;left -= IN * 2;VECTOR(0xFFEA,0xFFFA,EMU ? FLAGS & ~C816_P_X : FLAGS);
    } else if (c->irq && !(p & C816_P_I)) {
        left -= IN * 2;VECTOR(0xFFEE,0xFFFE,EMU ? FLAGS & ~C816_P_X : FLAGS);
    }
    if (left > 0) goto *ops[*at];
leave:
    c->a = a | bh;c->x = x;c->y = y;c->s = sp;c->d = d;c->dbr = dbr >> 16;c->pbr = pbr >> 16;
    c->p = FLAGS;c->pc = WHERE;c->left = left;
    return;

    #define L(h,l)          P(SUFFIX,h,l)
    #define SUFFIX          n_
    #define C816_OPS_N
    #include "c816_ops.h"
    #undef C816_OPS_N
    #undef SUFFIX

    #define C816_OPS_M
    #define M8              1
    #define SUFFIX          m1_
    #include "c816_ops.h"
    #undef M8
    #undef SUFFIX
    #if !EMU
    #define M8              0
    #define SUFFIX          m0_
    #include "c816_ops.h"
    #undef M8
    #undef SUFFIX
    #endif
    #undef C816_OPS_M

    #define C816_OPS_X
    #define X8              1
    #define SUFFIX          x1_
    #include "c816_ops.h"
    #undef X8
    #undef SUFFIX
    #if !EMU
    #define X8              0
    #define SUFFIX          x0_
    #include "c816_ops.h"
    #undef X8
    #undef SUFFIX
    #endif
    #undef C816_OPS_X
    #undef L
    #undef P_
    #undef P
    #undef FOR_N
    #undef FOR_M0
    #undef FOR_M1
    #undef FOR_X0
    #undef FOR_X1
}
