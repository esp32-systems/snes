// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      c816_state.c
//      Purpose :   WDC 65C816 processor : its reset
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************

#include <string.h>
#include "cpu65816.h"

void C816ResetState(C816STATE *c,uint16_t pc) {
    c->e = true;c->p = C816_P_M | C816_P_X | C816_P_I;
    c->s = 0x1FF;c->d = 0;c->dbr = c->pbr = 0;c->x &= 0xFF;c->y &= 0xFF;
    c->waiting = c->stopped = c->nmi = c->halt = c->wasHalted = false;c->irq = 0;
    c->pc = pc;c->left = c->kept = c->apart = 0;
}
