// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      c816_ops.h
//      Purpose :   WDC 65C816 processor : the instructions. c816_run.h includes it for each size of A, and of X and Y
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#ifdef C816_OPS_N
//
//      An interrupt that was waiting for I to be clear is taken after this
//
#define LOOK            { if (UNLIKELY(c->irq != 0)) { c->kept += left;left = 0; } }

    L(0,0): USE(2,0);at += 2;VECTOR(0xFFE6,0xFFFE,FLAGS | (EMU ? C816_P_X : 0));AGAIN;             // BRK
    L(0,2): USE(2,0);at += 2;VECTOR(0xFFE4,0xFFF4,FLAGS);AGAIN;                                     // COP
    L(4,0): {                                                                                       // RTI
        USE(1,2);uint32_t _p,_pc;
        PULL8(_p);PULL16(_pc);
        if (!EMU) { PULL8(pbr);pbr <<= 16; }
        SETFLAGS(_p);SETPC(_pc);LOOK;AGAIN;
    }
    L(1,0): BRANCH(!(fN & 0x8000));                                                                 // The branches
    L(3,0): BRANCH(fN & 0x8000);
    L(5,0): BRANCH(!(fV & 0x8000));
    L(7,0): BRANCH(fV & 0x8000);
    L(8,0): BRANCH(true);
    L(9,0): BRANCH(fC == 0);
    L(B,0): BRANCH(fC != 0);
    L(D,0): BRANCH(fZ != 0);
    L(F,0): BRANCH(fZ == 0);
    L(8,2): USE(3,1);{ const uint32_t _to = WHERE + 3 + B2;SETPC(_to);AGAIN; }                      // BRL

    L(2,0): USE(3,1);{ const uint32_t _to = B2,_w = WHERE + 2;PUSH16(_w);SETPC(_to);AGAIN; }        // JSR
    L(2,2): USE(4,1);{                                                                              // JSL
        const uint32_t _to = B3,_w = WHERE + 3;
        PUSHN8(pbr >> 16);PUSHN16(_w);NEWDONE;
        pbr = _to & 0xFF0000;GOTO(_to);AGAIN;
    }
    L(F,C): USE(3,1);{                                                                              // JSR (a,x)
        const uint32_t _w = WHERE + 2,_from = pbr | ((B2 + x) & 0xFFFF);uint32_t _to;
        PUSHN16(_w);NEWDONE;
        RD16(_to,_from);SETPC(_to);AGAIN;
    }
    L(6,0): USE(1,3);{ uint32_t _to;PULL16(_to);SETPC(_to + 1);AGAIN; }                             // RTS
    L(6,B): USE(1,2);{ uint32_t _to;PULLN16(_to);PULLN8(pbr);pbr <<= 16;NEWDONE;SETPC(_to + 1);AGAIN; } // RTL
    L(4,C): USE(3,0);{ const uint32_t _to = B2;SETPC(_to);AGAIN; }                                  // JMP
    L(5,C): USE(4,0);{ const uint32_t _to = B3;pbr = _to & 0xFF0000;GOTO(_to);AGAIN; }
    L(6,C): USE(3,0);{ const uint32_t _from = B2;uint32_t _to;LOW16(_to,_from);SETPC(_to);AGAIN; }
    L(7,C): USE(3,1);{ const uint32_t _from = pbr | ((B2 + x) & 0xFFFF);uint32_t _to;RD16(_to,_from);SETPC(_to);AGAIN; }
    L(D,C): USE(3,0);{ const uint32_t _from = B2;uint32_t _to;LOW16(_to,_from);LOW8(pbr,_from + 2);pbr <<= 16;SETPC(_to);AGAIN; }

    L(1,8): USE(1,1);fC = 0;NEXT(1);                                                                // The flags
    L(3,8): USE(1,1);fC = 1;NEXT(1);
    L(5,8): USE(1,1);p &= ~C816_P_I;LOOK;NEXT(1);
    L(7,8): USE(1,1);p |= C816_P_I;NEXT(1);
    L(B,8): USE(1,1);fV = 0;NEXT(1);
    L(D,8): USE(1,1);p &= ~C816_P_D;NEXT(1);
    L(F,8): USE(1,1);p |= C816_P_D;NEXT(1);
    L(C,2): USE(2,1);{ const uint32_t _w = FLAGS & ~B1;SETFLAGS(_w);LOOK;NEXT(2); }                 // REP
    L(E,2): USE(2,1);{ const uint32_t _w = FLAGS | B1;SETFLAGS(_w);NEXT(2); }                       // SEP
    L(0,8): USE(1,1);PUSH8(FLAGS);NEXT(1);
    L(2,8): USE(1,2);{ uint32_t _w;PULL8(_w);SETFLAGS(_w);LOOK;NEXT(1); }
    L(F,B): USE(1,1);{                                                                              // XCE
        const uint32_t _w = fC;
        fC = EMU;at++;
        if (_w == EMU) AGAIN;
        c->e = _w;
        if (_w) { sp = 0x100 | (sp & 0xFF);p |= C816_P_M | C816_P_X;SIZES; }
        goto leave;
    }

    L(0,B): USE(1,1);PUSHN16(d);NEWDONE;NEXT(1);                                                    // D, and the banks
    L(2,B): USE(1,2);PULLN16(d);NEWDONE;NZ16(d);NEXT(1);
    L(4,B): USE(1,1);PUSH8(pbr >> 16);NEXT(1);
    L(8,B): USE(1,1);PUSH8(dbr >> 16);NEXT(1);
    L(A,B): USE(1,2);if (EMU) { PULLN8(dbr);NEWDONE; } else PULL8(dbr);NZ8(dbr);dbr <<= 16;NEXT(1);
    L(5,B): USE(1,1);d = a | bh;NZ16(d);NEXT(1);                                                    // TCD
    L(1,B): USE(1,1);sp = EMU ? (0x100 | a) : (a | bh);NEXT(1);                                     // TCS
    L(9,A): USE(1,1);sp = EMU ? (0x100 | x) : x;NEXT(1);                                            // TXS

    L(F,4): USE(3,0);{ const uint32_t _w = B2;PUSHN16(_w);NEWDONE;NEXT(3); }                        // PEA
    L(D,4): USE(2,0);DL;LOW16(v,d + B1);PUSHN16(v);NEWDONE;NEXT(2);                                 // PEI
    L(6,2): USE(3,1);v = (WHERE + 3 + B2) & 0xFFFF;PUSHN16(v);NEWDONE;NEXT(3);                      // PER

    L(4,4): USE(3,2);{                                                                              // MVP : at one byte at a time, as the
        dbr = (uint32_t)B1 << 16;                                                                   // processor can be interrupted
        RD8(v,((uint32_t)at[2] << 16) | x);WR8(dbr | y,v);
        x = (x - 1) & (wide ? 0xFFFF : 0xFF);y = (y - 1) & (wide ? 0xFFFF : 0xFF);
        goto moved;
    }
    L(5,4): USE(3,2);{                                                                              // MVN
        dbr = (uint32_t)B1 << 16;
        RD8(v,((uint32_t)at[2] << 16) | x);WR8(dbr | y,v);
        x = (x + 1) & (wide ? 0xFFFF : 0xFF);y = (y + 1) & (wide ? 0xFFFF : 0xFF);
    }
    moved: {
        const uint32_t _w = ((a | bh) - 1) & 0xFFFF;
        if (p & C816_P_M) { a = _w & 0xFF;bh = _w & 0xFF00; } else a = _w;
        if (_w == 0xFFFF) at += 3;
        AGAIN;
    }
    L(E,A): USE(1,1);NEXT(1);                                                                       // NOP
    L(4,2): USE(2,0);NEXT(2);                                                                       // WDM
    L(C,B): USE(1,2);at++;c->waiting = true;goto look;                                              // WAI
    L(D,B): USE(1,2);at++;c->stopped = true;goto look;                                              // STP
#endif

#ifdef C816_OPS_M
#undef RDM
#undef WRM
#undef LOWM
#undef LOWWM
#undef IMMEDIATE
#if M8
#define RDM             RD8
#define WRM             WR8
#define LOWM            LOW8
#define LOWWM           LOWW8
#define IMMEDIATE(n)    { USE(2,0);v = B1; }
#else
#define RDM             RD16
#define WRM             WR16
#define LOWM            LOW16
#define LOWWM           LOWW16
#define IMMEDIATE(n)    { USE(3,0);v = B2; }
#endif
#undef NEXTM
#define NEXTM           NEXT(M8 ? 2 : 3)
//
//      The modes share their ends, by how long the instruction is. That is a jump more, but half the size, and on the board there is
//      little of the memory that this has to be in.
//
#undef TO
#undef TO_
#define TO_(s,n,h)      s##n##h
#define TO(s,n,h)       TO_(s,n,h)
#undef ALU
#define ALU(h,k,DO)                                                                                                                         \
    L(h,1): M_DPXI;goto TO(SUFFIX,two,h);           L(h,3): M_SR;goto TO(SUFFIX,low,h);                                                     \
    L(h,7): M_DPIL;goto TO(SUFFIX,two,h);           L(k,2): M_DPI;goto TO(SUFFIX,two,h);                                                    \
    L(k,3): M_SRIY;goto TO(SUFFIX,two,h);           L(k,5): M_DPX;goto TO(SUFFIX,low,h);                                                    \
    L(k,7): M_DPILY;goto TO(SUFFIX,two,h);          L(k,9): M_ABSY;goto TO(SUFFIX,three,h);                                                 \
    L(k,D): M_ABSX;goto TO(SUFFIX,three,h);         L(k,F): M_LONGX;goto TO(SUFFIX,four,h);                                                 \
    L(h,5): M_DP;TO(SUFFIX,low,h): LOWM(v,ea);DO(v);NEXT(2);                                                                                \
    L(k,1): M_DPIY;TO(SUFFIX,two,h): RDM(v,ea);DO(v);NEXT(2);                                                                               \
    L(h,D): M_ABS;TO(SUFFIX,three,h): RDM(v,ea);DO(v);NEXT(3);                                                                              \
    L(h,F): M_LONG;TO(SUFFIX,four,h): RDM(v,ea);DO(v);NEXT(4);                                                                              \
    L(h,9): IMMEDIATE();DO(v);NEXTM;
    ALU(0,1,ORA)
    ALU(2,3,AND)
    ALU(4,5,EOR)
    ALU(6,7,ADC)
    ALU(A,B,LDA)
    ALU(C,D,CMP)
    ALU(E,F,SBC)
    L(8,1): M_DPXI;goto TO(SUFFIX,two,sta);         L(8,3): M_SR;goto TO(SUFFIX,low,sta);           // STA
    L(8,7): M_DPIL;goto TO(SUFFIX,two,sta);         L(9,2): M_DPI;goto TO(SUFFIX,two,sta);
    L(9,3): M_SRIY;goto TO(SUFFIX,two,sta);         L(9,5): M_DPX;goto TO(SUFFIX,low,sta);
    L(9,7): M_DPILY;goto TO(SUFFIX,two,sta);        L(9,9): M_ABSYW;goto TO(SUFFIX,three,sta);
    L(9,D): M_ABSXW;goto TO(SUFFIX,three,sta);      L(9,F): M_LONGX;goto TO(SUFFIX,four,sta);
    L(8,5): M_DP;TO(SUFFIX,low,sta): LOWWM(ea,a);NEXT(2);
    L(9,1): M_DPIYW;TO(SUFFIX,two,sta): WRM(ea,a);NEXT(2);
    L(8,D): M_ABS;TO(SUFFIX,three,sta): WRM(ea,a);NEXT(3);
    L(8,F): M_LONG;TO(SUFFIX,four,sta): WRM(ea,a);NEXT(4);
    L(6,4): M_DP;LOWWM(ea,0);NEXT(2);               L(7,4): M_DPX;LOWWM(ea,0);NEXT(2);              // STZ
    L(9,C): M_ABS;WRM(ea,0);NEXT(3);                L(9,E): M_ABSXW;WRM(ea,0);NEXT(3);
    L(2,4): M_DP;LOWM(v,ea);BIT(v);NEXT(2);         L(3,4): M_DPX;LOWM(v,ea);BIT(v);NEXT(2);        // BIT
    L(2,C): M_ABS;RDM(v,ea);BIT(v);NEXT(3);         L(3,C): M_ABSX;RDM(v,ea);BIT(v);NEXT(3);
    L(8,9): IMMEDIATE();fZ = a & v;NEXTM;

#undef CHANGE_LOW
#undef CHANGE
#undef SHIFTS
#define CHANGE_LOW(DO)  { LOWM(v,ea);left -= IN;DO;LOWWM(ea,v);NEXT(2); }
#define CHANGE(DO)      { RDM(v,ea);left -= IN;DO;WRM(ea,v);NEXT(3); }
#define SHIFTS(h,k,DO)                                                                                                                      \
    L(k,6): M_DPX;goto TO(SUFFIX,alow,h);           L(k,E): M_ABSXW;goto TO(SUFFIX,athree,h);                                               \
    L(h,6): M_DP;TO(SUFFIX,alow,h): CHANGE_LOW(DO);                                                                                         \
    L(h,E): M_ABS;TO(SUFFIX,athree,h): CHANGE(DO);
    SHIFTS(0,1,ASL)
    SHIFTS(2,3,ROL)
    SHIFTS(4,5,LSR)
    SHIFTS(6,7,ROR)
    SHIFTS(C,D,DEC)
    SHIFTS(E,F,INC)
    L(0,A): USE(1,1);v = a;ASL;a = v;NEXT(1);       L(2,A): USE(1,1);v = a;ROL;a = v;NEXT(1);
    L(4,A): USE(1,1);v = a;LSR;a = v;NEXT(1);       L(6,A): USE(1,1);v = a;ROR;a = v;NEXT(1);
    L(1,A): USE(1,1);v = a;INC;a = v;NEXT(1);       L(3,A): USE(1,1);v = a;DEC;a = v;NEXT(1);
    L(0,4): M_DP;CHANGE_LOW(TSB);                   L(0,C): M_ABS;CHANGE(TSB);
    L(1,4): M_DP;CHANGE_LOW(TRB);                   L(1,C): M_ABS;CHANGE(TRB);

    L(4,8): USE(1,1);if (M8) PUSH8(a) else PUSH16(a);NEXT(1);                                       // PHA
    L(6,8): USE(1,2);if (M8) PULL8(a) else PULL16(a);NZM(a);NEXT(1);                                // PLA
    L(8,A): USE(1,1);a = x & MASKM;NZM(a);NEXT(1);                                                  // TXA
    L(9,8): USE(1,1);a = y & MASKM;NZM(a);NEXT(1);                                                  // TYA
    L(3,B): USE(1,1);NZ16(sp);if (M8) { a = sp & 0xFF;bh = sp & 0xFF00; } else a = sp;NEXT(1);      // TSC
    L(7,B): USE(1,1);NZ16(d);if (M8) { a = d & 0xFF;bh = d & 0xFF00; } else a = d;NEXT(1);          // TDC
    L(E,B): USE(1,2);                                                                               // XBA
        if (M8) { v = a;a = bh >> 8;bh = v << 8;NZ8(a); } else { a = ((a << 8) | (a >> 8)) & 0xFFFF;NZ8(a & 0xFF); }
        NEXT(1);
#endif

#ifdef C816_OPS_X
#undef RDX
#undef WRX
#undef LOWX
#undef LOWWX
#undef IMMEDIATE
#undef NEXTX
#undef MASKX
#define NEXTX           NEXT(X8 ? 2 : 3)
#define MASKX           (X8 ? 0xFF : 0xFFFF)
#if X8
#define RDX             RD8
#define WRX             WR8
#define LOWX            LOW8
#define LOWWX           LOWW8
#define IMMEDIATE(n)    { USE(2,0);v = B1; }
#else
#define RDX             RD16
#define WRX             WR16
#define LOWX            LOW16
#define LOWWX           LOWW16
#define IMMEDIATE(n)    { USE(3,0);v = B2; }
#endif
    L(A,2): IMMEDIATE();x = v;NZX(x);NEXTX;         L(A,0): IMMEDIATE();y = v;NZX(y);NEXTX;         // LDX, LDY
    L(A,6): M_DP;LOWX(x,ea);NZX(x);NEXT(2);         L(A,4): M_DP;LOWX(y,ea);NZX(y);NEXT(2);
    L(B,6): M_DPY;LOWX(x,ea);NZX(x);NEXT(2);        L(B,4): M_DPX;LOWX(y,ea);NZX(y);NEXT(2);
    L(A,E): M_ABS;RDX(x,ea);NZX(x);NEXT(3);         L(A,C): M_ABS;RDX(y,ea);NZX(y);NEXT(3);
    L(B,E): M_ABSY;RDX(x,ea);NZX(x);NEXT(3);        L(B,C): M_ABSX;RDX(y,ea);NZX(y);NEXT(3);
    L(8,6): M_DP;LOWWX(ea,x);NEXT(2);               L(8,4): M_DP;LOWWX(ea,y);NEXT(2);               // STX, STY
    L(9,6): M_DPY;LOWWX(ea,x);NEXT(2);              L(9,4): M_DPX;LOWWX(ea,y);NEXT(2);
    L(8,E): M_ABS;WRX(ea,x);NEXT(3);                L(8,C): M_ABS;WRX(ea,y);NEXT(3);
    L(E,0): IMMEDIATE();COMPARE(x,v,MASKX);NEXTX;   L(C,0): IMMEDIATE();COMPARE(y,v,MASKX);NEXTX;   // CPX, CPY
    L(E,4): M_DP;LOWX(v,ea);COMPARE(x,v,MASKX);NEXT(2); L(C,4): M_DP;LOWX(v,ea);COMPARE(y,v,MASKX);NEXT(2);
    L(E,C): M_ABS;RDX(v,ea);COMPARE(x,v,MASKX);NEXT(3); L(C,C): M_ABS;RDX(v,ea);COMPARE(y,v,MASKX);NEXT(3);
    L(E,8): USE(1,1);x = (x + 1) & MASKX;NZX(x);NEXT(1); L(C,8): USE(1,1);y = (y + 1) & MASKX;NZX(y);NEXT(1); // INX, INY
    L(C,A): USE(1,1);x = (x - 1) & MASKX;NZX(x);NEXT(1); L(8,8): USE(1,1);y = (y - 1) & MASKX;NZX(y);NEXT(1); // DEX, DEY
    L(D,A): USE(1,1);if (X8) PUSH8(x) else PUSH16(x);NEXT(1);                                       // PHX, PHY, PLX, PLY
    L(5,A): USE(1,1);if (X8) PUSH8(y) else PUSH16(y);NEXT(1);
    L(F,A): USE(1,2);if (X8) PULL8(x) else PULL16(x);NZX(x);NEXT(1);
    L(7,A): USE(1,2);if (X8) PULL8(y) else PULL16(y);NZX(y);NEXT(1);
    L(A,A): USE(1,1);x = X8 ? a & 0xFF : (a | bh);NZX(x);NEXT(1);                                   // TAX, TAY
    L(A,8): USE(1,1);y = X8 ? a & 0xFF : (a | bh);NZX(y);NEXT(1);
    L(B,A): USE(1,1);x = sp & MASKX;NZX(x);NEXT(1);                                                 // TSX
    L(9,B): USE(1,1);y = x;NZX(y);NEXT(1);                                                          // TXY, TYX
    L(B,B): USE(1,1);x = y;NZX(x);NEXT(1);
#endif
