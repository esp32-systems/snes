# *******************************************************************************************
# *******************************************************************************************
#
#       Name :      assembler.py
#       Purpose :   A small 65C816 assembler, for the programs in run.py
#       Date :      27th December 2026
#       Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
#
# *******************************************************************************************
# *******************************************************************************************
#
#       An instruction a line, or several with " : " between. "name:" is a label, and ".byte", ".word" and ".org" are known. A number
#       is $hex or decimal, or a label, perhaps with + or - another ; < > and ^ are its low, high and bank byte. An address is direct
#       if it is written with 1 or 2 hex digits, and long if with 6. ".a8" ".a16" ".x8" and ".x16" say what sizes the next # are ;
#       "sep" and "rep" do too.
#
# *******************************************************************************************
# *******************************************************************************************

import re

#       Each opcode, 16 in a row. i nothing, # by the size of A, x by that of X, b a byte, d direct, a absolute, l long, s the stack's, r relative.
ROWS = """
brk.b ora.(d,x) cop.b ora.d,s tsb.d ora.d asl.d ora.[d] php.i ora.# asl.i phd.i tsb.a ora.a asl.a ora.l
bpl.r ora.(d),y ora.(d) ora.(d,s),y trb.d ora.d,x asl.d,x ora.[d],y clc.i ora.a,y inc.i tcs.i trb.a ora.a,x asl.a,x ora.l,x
jsr.a and.(d,x) jsl.l and.d,s bit.d and.d rol.d and.[d] plp.i and.# rol.i pld.i bit.a and.a rol.a and.l
bmi.r and.(d),y and.(d) and.(d,s),y bit.d,x and.d,x rol.d,x and.[d],y sec.i and.a,y dec.i tsc.i bit.a,x and.a,x rol.a,x and.l,x
rti.i eor.(d,x) wdm.b eor.d,s mvp.m eor.d lsr.d eor.[d] pha.i eor.# lsr.i phk.i jmp.a eor.a lsr.a eor.l
bvc.r eor.(d),y eor.(d) eor.(d,s),y mvn.m eor.d,x lsr.d,x eor.[d],y cli.i eor.a,y phy.i tcd.i jml.l eor.a,x lsr.a,x eor.l,x
rts.i adc.(d,x) per.R adc.d,s stz.d adc.d ror.d adc.[d] pla.i adc.# ror.i rtl.i jmp.(a) adc.a ror.a adc.l
bvs.r adc.(d),y adc.(d) adc.(d,s),y stz.d,x adc.d,x ror.d,x adc.[d],y sei.i adc.a,y ply.i tdc.i jmp.(a,x) adc.a,x ror.a,x adc.l,x
bra.r sta.(d,x) brl.R sta.d,s sty.d sta.d stx.d sta.[d] dey.i bit.# txa.i phb.i sty.a sta.a stx.a sta.l
bcc.r sta.(d),y sta.(d) sta.(d,s),y sty.d,x sta.d,x stx.d,y sta.[d],y tya.i sta.a,y txs.i txy.i stz.a sta.a,x stz.a,x sta.l,x
ldy.x lda.(d,x) ldx.x lda.d,s ldy.d lda.d ldx.d lda.[d] tay.i lda.# tax.i plb.i ldy.a lda.a ldx.a lda.l
bcs.r lda.(d),y lda.(d) lda.(d,s),y ldy.d,x lda.d,x ldx.d,y lda.[d],y clv.i lda.a,y tsx.i tyx.i ldy.a,x lda.a,x ldx.a,y lda.l,x
cpy.x cmp.(d,x) rep.b cmp.d,s cpy.d cmp.d dec.d cmp.[d] iny.i cmp.# dex.i wai.i cpy.a cmp.a dec.a cmp.l
bne.r cmp.(d),y cmp.(d) cmp.(d,s),y pei.d cmp.d,x dec.d,x cmp.[d],y cld.i cmp.a,y phx.i stp.i jml.[a] cmp.a,x dec.a,x cmp.l,x
cpx.x sbc.(d,x) sep.b sbc.d,s cpx.d sbc.d inc.d sbc.[d] inx.i sbc.# nop.i xba.i cpx.a sbc.a inc.a sbc.l
beq.r sbc.(d),y sbc.(d) sbc.(d,s),y pea.a sbc.d,x inc.d,x sbc.[d],y sed.i sbc.a,y plx.i xce.i jsr.(a,x) sbc.a,x inc.a,x sbc.l,x
"""
TABLE = {}
for number,entry in enumerate(ROWS.split()):
    name,mode = entry.split(".")
    TABLE.setdefault(name,{})[mode] = number
assert number == 255

FORMS = ((r"\((.+),x\)$","({0},x)"),(r"\((.+),s\),y$","({0},s),y"),(r"\((.+)\),y$","({0}),y"),(r"\[(.+)\],y$","[{0}],y"),(r"\((.+)\)$","({0})"),
         (r"\[(.+)\]$","[{0}]"),(r"(.+),x$","{0},x"),(r"(.+),y$","{0},y"),(r"(.+),s$","{0},s"),(r"(.+)$","{0}"))

class Assembler:
    def __init__(self,source,origin):
        self.labels = {}
        for self.isLast in (False,True): self._Pass(source,origin)

    def _Value(self,text):
        text = text.strip()
        if text[0] in "<>^": return self._Value(text[1:]) >> { "<":0,">":8,"^":16 }[text[0]] & 0xFF
        total,sign = 0,1
        for part in re.findall(r"[+-]|[^+-]+",text):
            part = part.strip()
            if part in "+-": sign = 1 if part == "+" else -1;continue
            if part[0] == "$": n = int(part[1:],16)
            elif part.isdigit(): n = int(part)
            elif part in self.labels: n = self.labels[part]
            elif not self.isLast: n = 0x8000
            else: raise ValueError("What is " + part)
            total += sign * n
        return total

    def _Pass(self,source,origin):
        self.origin = self.at = origin
        self.data,self.a,self.x = bytearray(),1,1
        for line in source.split("\n"):
            for text in line.split(";")[0].split(" : "):
                text = text.strip()
                m = re.match(r"(\w+):\s*",text)
                if m: self.labels[m.group(1)] = self.at;text = text[m.end():]
                if text: self._Line(text)

    def _Out(self,*data): self.data += bytes(d & 0xFF for d in data);self.at = self.origin + len(self.data)
    def _Number(self,opcode,value,size): self._Out(opcode,*[ value >> (8 * i) for i in range(size) ])

    def _Line(self,text):
        word,_,rest = text.partition(" ")
        word,rest = word.lower(),rest.strip().lower()
        if word in (".a8",".a16"): self.a = 1 if word == ".a8" else 2;return
        if word in (".x8",".x16"): self.x = 1 if word == ".x8" else 2;return
        if word == ".org": self._Out(*[ 0xFF ] * (self._Value(rest) - self.at));return
        if word == ".byte": self._Out(*[ self._Value(v) for v in rest.split(",") ]);return
        if word == ".word": [ self._Out(self._Value(v),self._Value(v) >> 8) for v in rest.split(",") ];return
        modes = TABLE[word]
        if rest in ("","a"): self._Out(modes["i"]);return
        if "m" in modes: to,source = [ self._Value(v) for v in rest.split(",")[::-1] ];self._Out(modes["m"],to,source);return
        if rest[0] == "#":
            value = self._Value(rest[1:])
            if word in ("sep","rep"):
                size = 1 if word == "sep" else 2
                if value & 0x20: self.a = size
                if value & 0x10: self.x = size
            mode = [ m for m in "#xb" if m in modes ][0]
            self._Number(modes[mode],value,{ "#":self.a,"x":self.x,"b":1 }[mode]);return
        for mode,size,most in (("r",1,128),("R",2,32768)):
            if mode in modes:
                offset = self._Value(rest) - self.at - 1 - size
                if self.isLast and not -most <= offset < most: raise ValueError("Too far : " + text)
                self._Number(modes[mode],offset,size);return
        for form,mode in FORMS:
            m = re.match(form,rest)
            if m: break
        digits = re.match(r"\$([0-9a-f]+)$",m.group(1))
        size = "a" if digits is None else { 1:"d",2:"d",3:"a",4:"a" }.get(len(digits.group(1)),"l")
        for size in size + "dal":                                                   # What it looks like, or else what there is
            if mode.format(size) in modes: break
        else: raise ValueError("No such instruction : " + text)
        self._Number(modes[mode.format(size)],self._Value(m.group(1)),{ "d":1,"a":2,"l":3 }[size])

def Assemble(source,origin): return bytes(Assembler(source,origin).data)
