// *******************************************************************************************
// *******************************************************************************************
//
//      Name :      spc700_disassemble.c
//      Purpose :   SPC700 disassembler, in lower case with its numbers in upper case
//      Date :      27th December 2026
//      Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
//
// *******************************************************************************************
// *******************************************************************************************
//
//      In the names of the instructions a capital is something to fill in :
//          D a direct page address, E the second of two (it is first in memory), A 16 bits, I a number, J a number that is before
//          the direct page address in memory, R where a branch goes, M an address and a bit of it, N the top 3 bits of the opcode,
//          T the top 4, and U an address in the last page.
//

#include <stdio.h>
#include "spc700_module.h"

static const char *const names[256] = {
    "nop","tcall T","set1 D.N","bbs D.N,R","or a,D","or a,A","or a,(x)","or a,[D+x]",
    "or a,#I","or D,E","or1 c,M","asl D","asl A","push psw","tset1 A","brk",
    "bpl R","tcall T","clr1 D.N","bbc D.N,R","or a,D+x","or a,A+x","or a,A+y","or a,[D]+y",
    "or D,#J","or (x),(y)","decw D","asl D+x","asl a","dec x","cmp x,A","jmp [A+x]",
    "clrp","tcall T","set1 D.N","bbs D.N,R","and a,D","and a,A","and a,(x)","and a,[D+x]",
    "and a,#I","and D,E","or1 c,/M","rol D","rol A","push a","cbne D,R","bra R",
    "bmi R","tcall T","clr1 D.N","bbc D.N,R","and a,D+x","and a,A+x","and a,A+y","and a,[D]+y",
    "and D,#J","and (x),(y)","incw D","rol D+x","rol a","inc x","cmp x,D","call A",
    "setp","tcall T","set1 D.N","bbs D.N,R","eor a,D","eor a,A","eor a,(x)","eor a,[D+x]",
    "eor a,#I","eor D,E","and1 c,M","lsr D","lsr A","push x","tclr1 A","pcall U",
    "bvc R","tcall T","clr1 D.N","bbc D.N,R","eor a,D+x","eor a,A+x","eor a,A+y","eor a,[D]+y",
    "eor D,#J","eor (x),(y)","cmpw ya,D","lsr D+x","lsr a","mov x,a","cmp y,A","jmp A",
    "clrc","tcall T","set1 D.N","bbs D.N,R","cmp a,D","cmp a,A","cmp a,(x)","cmp a,[D+x]",
    "cmp a,#I","cmp D,E","and1 c,/M","ror D","ror A","push y","dbnz D,R","ret",
    "bvs R","tcall T","clr1 D.N","bbc D.N,R","cmp a,D+x","cmp a,A+x","cmp a,A+y","cmp a,[D]+y",
    "cmp D,#J","cmp (x),(y)","addw ya,D","ror D+x","ror a","mov a,x","cmp y,D","reti",
    "setc","tcall T","set1 D.N","bbs D.N,R","adc a,D","adc a,A","adc a,(x)","adc a,[D+x]",
    "adc a,#I","adc D,E","eor1 c,M","dec D","dec A","mov y,#I","pop psw","mov D,#J",
    "bcc R","tcall T","clr1 D.N","bbc D.N,R","adc a,D+x","adc a,A+x","adc a,A+y","adc a,[D]+y",
    "adc D,#J","adc (x),(y)","subw ya,D","dec D+x","dec a","mov x,sp","div ya,x","xcn a",
    "ei","tcall T","set1 D.N","bbs D.N,R","sbc a,D","sbc a,A","sbc a,(x)","sbc a,[D+x]",
    "sbc a,#I","sbc D,E","mov1 c,M","inc D","inc A","cmp y,#I","pop a","mov (x)+,a",
    "bcs R","tcall T","clr1 D.N","bbc D.N,R","sbc a,D+x","sbc a,A+x","sbc a,A+y","sbc a,[D]+y",
    "sbc D,#J","sbc (x),(y)","movw ya,D","inc D+x","inc a","mov sp,x","das a","mov a,(x)+",
    "di","tcall T","set1 D.N","bbs D.N,R","mov D,a","mov A,a","mov (x),a","mov [D+x],a",
    "cmp x,#I","mov A,x","mov1 M,c","mov D,y","mov A,y","mov x,#I","pop x","mul ya",
    "bne R","tcall T","clr1 D.N","bbc D.N,R","mov D+x,a","mov A+x,a","mov A+y,a","mov [D]+y,a",
    "mov D,x","mov D+y,x","movw D,ya","mov D+x,y","dec y","mov a,y","cbne D+x,R","daa a",
    "clrv","tcall T","set1 D.N","bbs D.N,R","mov a,D","mov a,A","mov a,(x)","mov a,[D+x]",
    "mov a,#I","mov x,A","not1 M","mov y,D","mov y,A","notc","pop y","sleep",
    "beq R","tcall T","clr1 D.N","bbc D.N,R","mov a,D+x","mov a,A+x","mov a,A+y","mov a,[D]+y",
    "mov x,D","mov x,D+y","mov D,E","mov y,D+x","inc y","mov y,a","dbnz y,R","stop"
};

/**
 * @brief      Disassemble one instruction.
 *
 * @param[in]  address  Where it is
 * @param[in]  read     Gives the byte at an address
 * @param      buffer   Where the text goes, which needs 24 characters
 *
 * @return     How long it is
 */
int SPCDisassemble(uint16_t address,uint8_t (*read)(uint32_t),char *buffer) {
    const uint8_t opcode = read(address);
    const char *s = names[opcode];
    int size = 1,first = 1;                                                         // first is where the direct page address is
    for (const char *t = s;*t != '\0';t++) {
        if (*t == 'D' || *t == 'E' || *t == 'I' || *t == 'J' || *t == 'R' || *t == 'U') size++;
        if (*t == 'A' || *t == 'M') size += 2;
        if (*t == 'E' || *t == 'J') first = 2;
    }
    const uint8_t b1 = read((uint16_t)(address + 1)),b2 = read((uint16_t)(address + 2));
    const int word = b1 | (b2 << 8);
    for (;*s != '\0';s++) {
        switch (*s) {
            case 'D': buffer += sprintf(buffer,"$%02X",(first == 2) ? b2 : b1);break;
            case 'E': case 'I': case 'J': buffer += sprintf(buffer,"$%02X",b1);break;
            case 'A': buffer += sprintf(buffer,"$%04X",word);break;
            case 'M': buffer += sprintf(buffer,"$%04X.%d",word & 0x1FFF,word >> 13);break;
            case 'N': buffer += sprintf(buffer,"%d",opcode >> 5);break;
            case 'T': buffer += sprintf(buffer,"%d",opcode >> 4);break;
            case 'U': buffer += sprintf(buffer,"$FF%02X",b1);break;
            case 'R': buffer += sprintf(buffer,"$%04X",(uint16_t)(address + size + (int8_t)((size == 3) ? b2 : b1)));break;
            default: *buffer++ = *s;break;
        }
    }
    *buffer = '\0';
    return size;
}
