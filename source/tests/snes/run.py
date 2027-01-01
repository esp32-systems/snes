# *******************************************************************************************
# *******************************************************************************************
#
#       Name :      run.py
#       Purpose :   Check the processors, picture, sound, cartridges, pads, and what is saved
#       Date :      27th December 2026
#       Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
#
# *******************************************************************************************
# *******************************************************************************************
#
#       python3 run.py              It needs nothing else : its programs are here, and assembled by assembler.py.
#       python3 run.py <directory>  Then run every cartridge there too, and see that each draws something.
#
#       A test's cartridge is made of 32K pieces. At $7F00 of each is its number.
#
# *******************************************************************************************
# *******************************************************************************************

import glob,io,os,socket,struct,subprocess,sys,tempfile,time,zipfile
from assembler import Assemble

HERE = os.path.dirname(os.path.abspath(__file__))
PROGRAM = os.path.join(HERE,"../../../build/snes")
sys.path.insert(0,os.path.join(HERE,"../../scripts"))
wrong = 0

def Check(name,ok,why = ""):
    global wrong
    wrong += not ok
    print("{0:<56} {1} {2}".format(name,"ok" if ok else "WRONG","" if ok else why))

START = """
start: sei : clc : xce : rep #$38 : ldx #$1fff : txs : lda #0 : tcd : sep #$20 : pha : plb
lda #$8f : sta $2100 : stz $4200 : stz $420c : stz $420b
"""
LOROM,HIROM,EXHIROM = 0x20,0x21,0x25
WHERE = { LOROM:0,HIROM:0x8000,EXHIROM:0x408000 }                                           # Bank 0's 8000 in the file

def Cartridge(source,kind = LOROM,pieces = 4,ram = 0,chip = 0,country = 1,nmi = "none",irq = "none"):
    """ram is its K, as a power of 2. A program has none, nmi and irq to use, and stops at its end. A is 8 bits, X and Y 16."""
    vectors = "\n .org $ffe4\n .word none,none,none,{0},none,{1},0,0,none,none,none,none,start,none".format(nmi,irq)
    code = bytearray(Assemble(START + source + "\nstop: jmp stop\nnone: rti\n" + vectors,0x8000))
    assert len(code) == 0x8000
    code[0x7FC0:0x7FDC] = b"TEST".ljust(21) + bytes((kind,chip or (2 if ram else 0),9,ram,country,0x33,0))
    rom = bytearray(pieces * 0x8000)
    for n in range(pieces): rom[n * 0x8000 + 0x7F00] = n
    code[0x7F00] = WHERE[kind] // 0x8000
    rom[WHERE[kind]:WHERE[kind] + 0x8000] = code
    at = WHERE[kind] + 0x7FDC
    rom[at:at + 4] = b"\xFF\xFF\0\0"
    total = sum(rom) & 0xFFFF
    rom[at:at + 4] = struct.pack("<HH",total ^ 0xFFFF,total)
    return bytes(rom)

class Result: pass

def Run(work,cartridge,frames,*options,name = "t.sfc"):
    paths = [ os.path.join(work,n) for n in ("dump","ppu","shot","sound") ]
    if cartridge is not None:
        with open(os.path.join(work,name),"wb") as f: f.write(cartridge)
    subprocess.run([ PROGRAM,"-storage",work,"-headless","-speed","0","-frames",str(frames),"-start","/" + name,"-dump",paths[0],"-dumpppu",paths[1],
                     "-screenshot",paths[2],"-samples",paths[3],*options ],check = True,stdout = subprocess.DEVNULL,stderr = subprocess.DEVNULL)
    r = Result()
    r.memory,ppu,shot,r.sound = [ open(p,"rb").read() for p in paths ]
    r.video,r.colours,r.objects,r.shot = ppu[:0x10000],ppu[0x10000:0x10200],ppu[0x10200:0x10420],shot[shot.index(b"255\n") + 4:]
    return r

def Pixel(r,x,y): return tuple(r.shot[((24 + y * 3 + 1) * 1280 + 256 + x * 3 + 1) * 3:][:3])
def Set(*writes): return " : ".join("lda #{0} : sta ${1:04x}".format(v & 0xFF,a) for a,v in writes) + "\n"
def Word(a,v): return "rep #$20 : lda #{0} : sta ${1:04x} : sep #$20\n".format(v,a)

# *******************************************************************************************
#
#                                 The processor, and its own chip
#
# *******************************************************************************************

def Processor(work):
    tests = (                                                                               # What it does, then A, 16 bits, and the flags
        ("adc, 16 bits","clc : lda #$7fff : adc #1",0x8000,0xC0),
        ("adc, decimal","sed : sec : lda #$1999 : adc #$2800 : cld",0x4800,0x00),
        ("sbc, decimal","sed : sec : lda #$1000 : sbc #$0001 : cld",0x0999,0x01),
        ("8 bits leaves the other half","lda #$1234 : sep #$20 : lda #$56 : rep #$20",0x1256,0x00),
        ("xba","lda #$1280 : xba",0x8012,0x00),
        ("(d,s),y","pea $0400 : ldy #4 : lda #$abcd : sta $0404 : lda #0 : lda ($1,s),y : plx : tax",0xABCD,0x80),
        ("[d],y, over a bank","lda #$fffe : sta $10 : lda #$007e : sta $12 : lda #$2468 : sta $7f0002 : ldy #4 : lda [$10],y",0x2468,0x00),
        ("mvn","ldx #<from : lda #from : tax : ldy #$0500 : lda #3 : mvn $00,$00 : lda $0502",0x4433,0x00),
        ("tsb","lda #$00f0 : sta $20 : lda #$0011 : tsb $20 : lda $20",0x00F1,0x00),
        ("jsr (a,x) and rts","ldx #2 : lda #0 : jsr (table,x)",0x0077,0x00),
        ("per, and a long branch","per there : pla : cmp #there : beq good : lda #1 : brl over\ngood: lda #$0042\nover: clc",0x0042,0x00))
    code = "rep #$30 : ldy #0 : sty $30\n" + "\n".join("rep #$30 : clv : clc : " + t[1] + " : jsr store" for t in tests)
    code += "\njmp stop\nstore: php : ldy $30 : sta $0300,y : sep #$20 : pla : and #$c1 : sta $0302,y : rep #$20 : tya : clc : adc #4 : sta $30 : rts\n"
    code += "from: .byte $11,$22,$33,$44\ntable: .word 0,called\ncalled: lda #$77 : rts\nthere:"
    r = Run(work,Cartridge(code),10)
    for i,(name,_,a,p) in enumerate(tests):
        got = struct.unpack_from("<HB",r.memory,0x300 + i * 4)
        Check("Processor : " + name,got[0] == a and got[1] & 0xC1 & (0xC0 if "adc" not in name and "sbc" not in name else 0xC1) == p,"{0:04X} {1:02X}".format(*got))
    r = Run(work,Cartridge("sec : xce : ldx #$ff : txs : inx : txa : sta $01ff : php : pla : sta $300 : tsx : stx $301 : clc : xce"),10)
    Check("Processor : emulation",r.memory[0x301] == 0xFF and r.memory[0x300] & 0x30 == 0x30,r.memory[0x300:0x302].hex())
    maths = Set((0x4202,200),(0x4203,123)) + "nop : nop : nop : nop : ldx $4216 : stx $300\n" + Word(0x4204,50000) + Set((0x4206,77)) + "nop : nop : nop : nop : nop : nop : nop : nop : ldx $4214 : stx $302 : ldx $4216 : stx $304"
    got = struct.unpack_from("<3H",Run(work,Cartridge(maths),10).memory,0x300)
    Check("Its multiplier and divider",got == (24600,649,27),str(got))

def Time(work):
    #       A loop of 26 cycles (or so) in the slow memory is counted from one interrupt to the next
    code = "jmp main\nnmi: rep #$30 : lda $40 : inc a : sta $40 : cmp #20 : bne n20 : stz $42 : stz $44\nn20: cmp #60 : bne n60 : lda $42 : sta $300 : lda $44 : sta $302\nn60: lda $4210 : rti\n"
    code += "main: rep #$30 : stz $40 : stz $42 : stz $44 : sep #$20 : lda #$80 : sta $4200 : rep #$20\nloop: inc $42 : bne loop : inc $44 : bra loop"
    for name,country,lines in (("NTSC",1,262),("PAL",2,312)):
        m = Run(work,Cartridge(code,nmi = "nmi",country = country),80).memory
        got = struct.unpack_from("<I",m,0x300)[0] / 40
        #       inc is 2 bytes and 5 more, 4 of them memory's, and bne 2 bytes and 1 inside. 40 of a line's 1364 are the memory's refresh
        want = lines * (1364 - 40) / (8 * 6 + 6 + 8 * 2 + 6)
        Check("Time : a frame is {0} lines, {1}".format(lines,name),abs(got - want) < want * 0.01,"{0:.0f}, not {1:.0f}".format(got,want))
    code = "jmp main\nirq: rep #$30 : inc $300 : sep #$20 : lda $4211 : lda $2137 : lda $213d : sta $302 : lda $213c : sta $303 : rti\nmain: rep #$20 : stz $300 : sep #$20\n"
    code += Word(0x4209,100) + Word(0x4207,150) + Set((0x4200,0x30)) + "cli"
    m = Run(work,Cartridge(code,irq = "irq"),30).memory
    Check("Time : an interrupt at a line and dot",25 <= m[0x300] <= 31 and m[0x302] == 100 and 155 < m[0x303] < 230,m[0x300:0x304].hex())

def Copying(work):
    code = Set((0x2115,0x80)) + Word(0x2116,0x1000) + Set((0x4300,1),(0x4301,0x18),(0x4304,0)) + Word(0x4302,"from") + Word(0x4305,8) + Set((0x420B,1))
    code += Set((0x2181,0),(0x2182,8),(0x2183,1),(0x4310,0),(0x4311,0x80),(0x4314,0)) + Word(0x4312,"from") + Word(0x4315,4) + Set((0x420B,2)) + "ldx $4312 : stx $300 : ldx $4315 : stx $302\n"
    code += Set((0x4320,0x08),(0x4321,0x80),(0x4324,0)) + Word(0x4322,"from+7") + Word(0x4325,3) + Set((0x420B,4))
    r = Run(work,Cartridge(code + "jmp stop\nfrom: .byte 1,2,3,4,5,6,7,8"),10)
    Check("DMA : to the picture's memory",r.video[0x2000:0x2008] == bytes(range(1,9)),r.video[0x2000:0x2008].hex())
    Check("DMA : to the work memory, and one byte many times",r.memory[0x10800:0x10807] == b"\1\2\3\4\x08\x08\x08",r.memory[0x10800:0x10807].hex())
    Check("DMA : what is left in its registers",r.memory[0x302:0x304] == b"\0\0" and r.memory[0x300] | r.memory[0x301] << 8 > 0x8000)

# *******************************************************************************************
#
#                                        The picture
#
# *******************************************************************************************

BLACK,RED,GREEN,BLUE,WHITE = 0,0x1F,0x3E0,0x7C00,0x7FFF
SEEN = { BLACK:(0,0,0),RED:(255,0,0),GREEN:(0,255,0),BLUE:(0,0,255),WHITE:(255,255,255) }
CLEAR = Set((0x2115,0x80)) + "ldx #0 : stx $2116 : txy\nclear: stx $2118 : iny : cpy #$8000 : bne clear\nldx #0\nzero: stz $2100,x : inx : cpx #$34 : beq zeroed : cpx #$18 : beq zero2 : bra zero\nzero2: inx : bra zero\nzeroed: lda #$8f : sta $2100 : lda #$80 : sta $2115\n" + \
    "stz $2102 : stz $2103 : ldx #0 : lda #$f0\nhide: sta $2104 : inx : cpx #$220 : bne hide\n"
def Colours(*pairs): return "".join("lda #{0} : sta $2121 : lda #{1} : sta $2122 : lda #{2} : sta $2122\n".format(n,c & 255,c >> 8) for n,c in pairs)
def Video(at,*words): return "ldx #{0} : stx $2116 : ".format(at) + " : ".join("ldx #{0} : stx $2118".format(w) for w in words) + "\n"
def Tile(at,bits,colour):                                                                   # All of it one colour. at is in words
    return "".join("ldx #{0} : stx $2116\nldy #8\nt{0}: ldx #{1} : stx $2118 : dey : bne t{0}\n".format(at + p * 8,(0xFF if colour >> (p * 2) & 1 else 0) | (0xFF00 if colour >> (p * 2 + 1) & 1 else 0)) for p in range(bits // 2))
def Objects(*objects): return Set((0x2102,0),(0x2103,0)) + "".join("lda #{0} : sta $2104\n".format(v) for o in objects for v in o) + Set((0x2102,0),(0x2103,1)) + " : ".join([ "stz $2104" ] * 32) + "\n"
SHOW = Set((0x2100,0x0F))
MAP,TILES = 0x4000,0x1000                                                                   # Of the first background, in words

def Shown(r,x,y): return next((k for k,v in SEEN.items() if all(abs(a - b) < 12 for a,b in zip(v,Pixel(r,x,y)))),Pixel(r,x,y))

def Picture(work):
    first = CLEAR + Set((0x2107,MAP >> 8),(0x210B,TILES >> 12),(0x210E,0xFF),(0x210E,0xFF),(0x212C,1))
    def At(x,y): return MAP + y * 32 + x
    box = ((23,16),(24,16),(31,23),(32,16),(24,24))
    for mode,bits,palette,colour in ((0,2,8,3),(1,4,32,9),(3,8,0,200),(4,8,0,77)):
        code = first + Set((0x2105,mode)) + Colours((0,BLACK),(palette + colour,RED)) + Tile(TILES + bits * 4,bits,colour) + Video(At(3,2),1 | (2 << 10 if bits < 8 else 0)) + SHOW
        r = Run(work,Cartridge(code),15)
        got = [ Shown(r,*at) for at in box ]
        Check("Picture : mode {0}, a tile's place and colour".format(mode),got == [ BLACK,RED,RED,BLACK,BLACK ],str(got))
    code = first + Set((0x2105,5),(0x212D,1)) + Colours((9,RED)) + Tile(TILES + 32,4,9) + Tile(TILES + 48,4,9) + Video(At(3,2),2) + SHOW
    got = [ Shown(Run(work,Cartridge(code),15),*at) for at in box ]
    Check("Picture : mode 5, 512 across",got == [ BLACK,RED,RED,BLACK,BLACK ],str(got))
    #       Mode 7 : one tile, twice its size
    mode7 = CLEAR + Set((0x2105,7),(0x212C,1),(0x211B,0x80),(0x211B,0),(0x211C,0),(0x211C,0),(0x211D,0),(0x211D,0),(0x211E,0x80),(0x211E,0),(0x211F,0),(0x211F,0),(0x2120,0),(0x2120,0)) + Colours((5,GREEN))
    mode7 += "ldx #64 : stx $2116 : ldy #64\nseven: lda #5 : sta $2119 : dey : bne seven\n" + Set((0x2115,0)) + "ldx #{0} : stx $2116 : lda #1 : sta $2118\n".format(128 * 2 + 3) + SHOW
    r = Run(work,Cartridge(mode7),15)
    got = [ Shown(r,*at) for at in ((47,40),(48,40),(63,40),(64,40),(50,30),(50,32),(50,46),(50,48)) ]
    Check("Picture : mode 7, twice the size",got == [ BLACK,GREEN,GREEN,BLACK,BLACK,GREEN,GREEN,BLACK ],str(got))

    #       Two backgrounds in mode 1 : the first a red tile, the second green everywhere but at the top
    two = first + Set((0x2105,1),(0x2108,0x48),(0x210B,0x21),(0x212C,3)) + Colours((0,BLACK),(9,RED),(16 + 6,GREEN)) + Tile(TILES + 16,4,9) + Tile(0x2000 + 16,4,6)
    two += "ldx #$4800 : stx $2116 : ldy #$400\nfill: ldx #$0401 : stx $2118 : dey : bne fill\n" + Video(At(3,2),1)
    r = Run(work,Cartridge(two + SHOW),15)
    Check("Picture : one background in front of another",Shown(r,26,18) == RED and Shown(r,40,18) == GREEN)
    r = Run(work,Cartridge(two + Set((0x210D,3),(0x210D,0),(0x210E,4),(0x210E,0)) + SHOW),15)
    got = [ Shown(r,*at) for at in ((20,14),(21,14),(28,14),(29,14),(24,10),(24,11),(24,18),(24,19)) ]
    Check("Picture : scrolling",got == [ GREEN,RED,RED,GREEN,GREEN,RED,RED,GREEN ],str(got))
    r = Run(work,Cartridge(two + Set((0x2123,0x02),(0x2126,26),(0x2127,28),(0x212E,1)) + SHOW),15)
    got = [ Shown(r,x,18) for x in (25,26,28,29) ]
    Check("Picture : a window",got == [ RED,GREEN,GREEN,RED ],str(got))
    r = Run(work,Cartridge(two + Set((0x212C,1),(0x212D,2),(0x2130,2),(0x2131,0x01)) + SHOW),15)
    Check("Picture : adding colours",Pixel(r,26,18)[0] > 240 < Pixel(r,26,18)[1] and Pixel(r,26,18)[2] == 0 and Shown(r,40,18) == BLACK,str(Pixel(r,26,18)))
    r = Run(work,Cartridge(two + Set((0x2131,0xA2),(0x2132,0x5F)) + SHOW),15)
    Check("Picture : taking a fixed colour away",Shown(r,40,18) == BLACK and Shown(r,26,18) == RED,str(Pixel(r,40,18)))
    r = Run(work,Cartridge(two + Set((0x2131,0x42),(0x2132,0x20)) + SHOW),15)
    Check("Picture : half",100 < Pixel(r,40,18)[1] < 150,str(Pixel(r,40,18)))
    r = Run(work,Cartridge(two + Set((0x2106,0x71),(0x210D,1),(0x210D,0)) + SHOW),15)
    got = [ Shown(r,*at) for at in ((23,18),(24,16),(24,23),(31,20),(32,20)) ]
    Check("Picture : mosaic",got == [ RED,RED,RED,GREEN,GREEN ] or got[1:4] == [ RED,RED,RED ],str(got))
    r = Run(work,Cartridge(two + Set((0x2100,7))),15)
    Check("Picture : brightness",100 < Pixel(r,26,18)[0] < 150,str(Pixel(r,26,18)))

    #       Objects : one 8 across and one of 16, over the green
    small = two + Set((0x2101,0x01),(0x212C,0x13)) + Colours((128 + 1,BLUE),(128 + 16 + 1,WHITE)) + "".join(Tile(0x2000 + 16 * n,4,1) for n in (4,5,20,21))
    r = Run(work,Cartridge(small + Objects((50,99,4,0x30),(56,102,4,0x32),(24,15,4,0x00)) + SHOW),15)
    got = [ Shown(r,*at) for at in ((49,102),(50,99),(50,100),(57,106),(58,100),(58,105),(26,18)) ]
    Check("Picture : objects, and which is in front",(got[0],got[2],got[3],got[4],got[5]) == (GREEN,BLUE,BLUE,GREEN,WHITE),str(got))
    Check("Picture : one behind a background",got[6] == RED)
    big = small + Objects((50,99,4,0x30)) + Set((0x2102,0),(0x2103,1),(0x2104,2)) + SHOW
    r = Run(work,Cartridge(big),15)
    Check("Picture : a big object",Shown(r,65,110) == BLUE and Shown(r,66,110) == GREEN)
    r = Run(work,Cartridge(small + Objects(*[ (n * 6,100,4,0x30) for n in range(40) ]) + SHOW),15)
    Check("Picture : 32 objects in a line",Shown(r,31 * 6 + 3,104) == BLUE and Shown(r,34 * 6,104) == GREEN)

    lines = two + Set((0x4310,0),(0x4311,0x32),(0x4314,0),(0x212C,0),(0x2131,0x20)) + Word(0x4312,"list") + SHOW + "wait: lda $4212 : bpl wait : lda #2 : sta $420c\njmp stop\nlist: .byte 1,$e0,49,$3f,30,$e0,$82,$3f,$e0,1,$5f,0"
    r = Run(work,Cartridge(lines),15)
    got = [ Shown(r,10,y) for y in (10,48,60,78) ]
    Check("Picture : a colour for each line, by HDMA",got == [ RED,RED,BLACK,BLACK ] and Pixel(r,10,80)[0] > 200 and Shown(r,10,82) == Shown(r,10,200),str(got))
    r = Run(work,Cartridge(CLEAR + Video(0x1234,0x5678,0x9ABC) + "ldx #$1234 : stx $2116 : ldx $2139 : ldx $2139 : stx $300 : ldx $2139 : stx $302"),10)
    Check("Picture : its memory is read a word late",r.memory[0x300:0x304] == struct.pack("<2H",0x5678,0x9ABC),r.memory[0x300:0x304].hex())

# *******************************************************************************************
#
#                                         The sound
#
# *******************************************************************************************

def Sounds(registers,sample,more = b""):
    """A program for the sound's processor : set the chip's registers, then more. It is at $0200, and the samples from $0400."""
    code = b"".join(bytes((0x8F,r,0xF2,0x8F,v,0xF3)) for r,v in registers) + more + b"\x2F\xFE"
    return code.ljust(0x200,b"\0") + struct.pack("<2H",0x404,0x404) + sample

def Upload(data):
    source = "rep #$30 : ldy #0 : lda #$bbaa\nready: cmp $2140 : bne ready\nsep #$20 : ldx #$0200 : stx $2142 : lda #1 : sta $2141 : lda #$cc : sta $2140\nack: cmp $2140 : bne ack\n"
    source += "ldy #0\nsend: lda sound,y : sta $2141 : tya : sta $2140\nack2: cmp $2140 : bne ack2 : iny : cpy #{0} : bne send\n".format(len(data))
    source += "ldx #$0200 : stx $2142 : stz $2141 : tya : inc a : inc a : sta $2140\nack3: cmp $2140 : bne ack3\n"
    return source,"\njmp stop\nsound: .byte " + ",".join(str(b) for b in data)

def Hertz(sound,skip = 0.7):
    left = struct.unpack("<{0}h".format(len(sound) // 2),sound)[::2][int(skip * 48000):]
    middle = (max(left) + min(left)) / 2
    ups = [ i for i in range(1,len(left)) if left[i - 1] < middle <= left[i] ]
    return 48000 * (len(ups) - 1) / (ups[-1] - ups[0]) if len(ups) > 1 else 0

def Loud(sound,side = 0,start = 40000,end = 60000):
    some = struct.unpack("<{0}h".format(len(sound) // 2),sound)[side::2][start:end]
    return max(some) - min(some)

SQUARE = bytes((0xB3,)) + b"\x77" * 4 + b"\x99" * 4                                         # A block : 16 samples, half up and half down, over and over

def Sound(work):
    base = [ (0x6C,0x20),(0x0C,0x7F),(0x1C,0x7F),(0x5D,4),(0,0x7F),(1,0x7F),(2,0),(3,0x10),(4,0),(5,0),(7,0x7F),(0x5C,0) ]
    def Play(*changes,frames = 90,more = b"",sample = SQUARE):
        before,after = Upload(Sounds(base + list(changes) + [ (0x4C,1) ],sample,more))
        return Run(work,Cartridge(before + after),frames)
    r = Play()
    Check("Sound : a sample, 2000 Hz",abs(Hertz(r.sound) - 2000) < 20,"{0:.1f}".format(Hertz(r.sound)))
    loud = Loud(r.sound)
    Check("Sound : half the pitch",abs(Hertz(Play((3,8)).sound) - 1000) < 10)
    r = Play((0,0x20),(1,0))
    Check("Sound : volume, on each side",Loud(r.sound) < loud / 3 and Loud(r.sound,1) < 20 < loud,"{0} {1} {2}".format(loud,Loud(r.sound),Loud(r.sound,1)))
    Check("Sound : noise",Loud(Play((0x3D,1),(0x6C,0x3F)).sound) > loud / 4 and abs(Hertz(Play((0x3D,1),(0x6C,0x3F)).sound) - 2000) > 200)
    r = Play((5,0x8F),(6,0xF4))
    Check("Sound : an envelope that fades",Loud(r.sound,0,65000,69000) < Loud(r.sound,0,14000,18000) * 0.8,"{0} {1}".format(Loud(r.sound,0,14000,18000),Loud(r.sound,0,65000,69000)))
    Check("Sound : a sample that ends",Loud(Play(sample = bytes((0xB1,)) + SQUARE[1:]).sound) < 50)
    #       A timer, 8000 Hz / 80 : counted in port 1 for the main processor
    timer = bytes((0x8F,80,0xFA,0x8F,1,0xF1,0xCD,0,0xE4,0xFD,0xF0,0xFC,0x3D,0xD8,0xF5,0x2F,0xF7))
    before,after = Upload(Sounds([],b"",timer))
    watch = "sep #$20 : lda #$81 : sta $4200 : cli\nlook: lda $2141 : cmp $300 : beq look : sta $300 : rep #$20 : inc $302 : sep #$20 : bra look"
    count = "jmp main\nnmi: rep #$20 : pha : inc $310 : lda $310 : cmp #30 : bne a30 : stz $302\na30: cmp #90 : bne a90 : lda $302 : sta $312\na90: pla : rti\nmain: rep #$20 : stz $300 : stz $302 : stz $310 : sep #$20\n"
    m = Run(work,Cartridge(count + before + watch + after,nmi = "nmi"),140).memory
    got = struct.unpack_from("<H",m,0x312)[0]
    Check("Sound : its timer, 100 a second",97 <= got <= 103,str(got))

# *******************************************************************************************
#
#                                 The cartridges' maps, and files
#
# *******************************************************************************************

def Maps(work):
    for name,kind,pieces,places in (
        ("LoROM, 2M",LOROM,64,((0x00FF00,0),(0x01FF00,1),(0x3FFF00,63),(0x80FF00,0),(0xA5FF00,37),(0x41FF00,1),(0xFFFF00,63))),
        ("LoROM, 96K, which repeats",LOROM,3,((0x01FF00,1),(0x02FF00,2),(0x03FF00,2),(0x05FF00,1))),
        ("HiROM, 2M",HIROM,64,((0xC07F00,0),(0xC0FF00,1),(0xD57F00,42),(0x15FF00,43),(0x407F00,0),(0x95FF00,43),(0xFFFF00,63))),
        ("ExHiROM, 6M",EXHIROM,192,((0xC07F00,0),(0xFFFF00,127),(0x407F00,128),(0x5FFF00,191),(0x00FF00,129),(0x80FF00,1),(0x1FFF00,191)))):
        code = "\n".join("lda ${0:06x} : sta ${1:04x}".format(a,0x300 + i) for i,(a,_) in enumerate(places))
        r = Run(work,Cartridge(code,kind = kind,pieces = pieces),10)
        want = bytes(v for _,v in places)
        Check("Cartridge : " + name,r.memory[0x300:][:len(want)] == want,r.memory[0x300:][:len(want)].hex() + ", not " + want.hex())
    for name,kind,ram,a,b,same in (("LoROM's memory, 8K",LOROM,3,0x700123,0xF00123,True),("LoROM's, 2K, which repeats",LOROM,1,0x700123,0x700923,True),("HiROM's, 8K",HIROM,3,0x206123,0xA06123,True),
                                   ("LoROM's, 32K",LOROM,5,0x700123,0x702123,False)):
        code = "lda #$5a : sta ${0:06x} : lda #$33 : sta ${1:06x} : lda ${0:06x} : sta $300".format(a,b)
        got = Run(work,Cartridge(code,kind = kind,ram = ram),10).memory[0x300]
        Check("Cartridge : " + name,got == (0x33 if same else 0x5A),hex(got))
    chip = "sep #$20\n" + "".join("w{0}: lda $30c000 : bpl w{0} : lda #${1:02x} : sta $308000\n".format(i,v) for i,v in enumerate((0,0,0x40,0,0x60))) + "\n".join("lda $308000 : sta ${0:04x}".format(0x300 + i) for i in range(2))
    got = struct.unpack_from("<h",Run(work,Cartridge(chip,pieces = 32,chip = 3),10).memory,0x300)[0]
    Check("Cartridge : the DSP-1 multiplies",got == (0x4000 * 0x6000) >> 15,hex(got))
    second = """ldx #sa : stx $2203 : stz $2200
wait: lda $3012 : cmp #$5a : bne wait
ldx $3010 : stx $300 : lda $2300 : sta $302 : jmp stop
sa: clc : xce : rep #$10 : lda #0 : sta $2250 : ldx #300 : stx $2251 : ldx #200 : stx $2253 : nop : nop
ldx $2306 : stx $3010 : lda #$85 : sta $2209 : lda #$5a : sta $3012
end: jmp end"""
    got = Run(work,Cartridge(second,chip = 0x34),10).memory[0x300:0x303]
    Check("Cartridge : the SA-1 multiplies, and sends a message",got == struct.pack("<HB",60000,0x85),got.hex())
    waits = (0x8E,0x1E,0x30,0xAD,0x30,0x30,0x29,0x20,0xD0,0xF9,0x60)                 # stx $301e, wait for it, rts : the ROM is the chip's while it runs
    fx = "".join("lda #{0} : sta ${1:04x}\n".format(v,0x400 + i) for i,v in enumerate(waits)) + """stz $3034 : lda #$18 : sta $303a
ldx #fx : jsr $0400 : lda $700010 : sta $300 : jmp stop
fx: .byte $a0,20,$a1,7,$81,$a2,$10,$32,0,1"""                                              # ibt r0,#20 ; ibt r1,#7 ; mult r1 ; ibt r2,#$10 ; stw (r2) ; stop ; nop
    got = Run(work,Cartridge(fx,chip = 0x14),10).memory[0x300]
    Check("Cartridge : the Super FX multiplies, and writes its memory",got == 140,hex(got))
    m = Run(work,Cartridge("",chip = 0x55),10)
    Check("Cartridge : one whose chip isn't here is survived",m is not None)

def Files(work):
    code = "lda $700000 : sta $300 : lda $700001 : sta $301 : lda #$11 : sta $700000 : lda #$22 : sta $700001"
    where = os.path.join(work,"software/snes/saves/t.srm")
    Run(work,Cartridge(code,ram = 3),200)
    saved = open(where,"rb").read() if os.path.exists(where) else b""
    Check("Files : a battery's memory is saved",len(saved) == 0x2000 and saved[:2] == b"\x11\x22",str(len(saved)))
    r = Run(work,None,10)
    Check("Files : and is there the next time",r.memory[0x300:0x302] == b"\x11\x22",r.memory[0x300:0x302].hex())
    os.path.exists(where) and os.remove(where)
    Run(work,Cartridge(code,ram = 3,chip = 1),200)
    Check("Files : but not without a battery",not os.path.exists(where))
    whole = Cartridge("lda $01ff00 : sta $300",pieces = 32)
    data = io.BytesIO()
    with zipfile.ZipFile(data,"w",zipfile.ZIP_DEFLATED) as z: z.writestr("readme.txt","x");z.writestr("game.sfc",whole)
    Check("Files : one in a .zip",Run(work,data.getvalue(),10,name = "t.zip").memory[0x300] == 1)
    Check("Files : one with a copier's 512 bytes",Run(work,bytes(512) + whole,10,name = "t.smc").memory[0x300] == 1)
    for name,bad in (("an empty file",b""),("rubbish",b"\x55" * 50000),("one byte",b"\x78"),("half of its ROM",whole[:300000]),("a .zip that is cut off",data.getvalue()[:300])):
        try: Run(work,bad,5,name = "bad.zip" if "zip" in name else "bad.sfc");ok = True
        except subprocess.CalledProcessError as e: ok = e.returncode >= 0
        Check("Files : it survives " + name,ok)

# *******************************************************************************************
#
#                                 Pads, the mouse, and control.py
#
# *******************************************************************************************

AUTO = "jmp main\nnmi: rep #$30\nbusy: lda $4212 : and #1 : bne busy : ldx #6\nkeep: lda $4218,x : sta $300,x : dex : dex : bpl keep : rti\n.a8\nmain: lda #$81 : sta $4200"
BUTTONS = (("B","b",0x8000),("Y","y",0x4000),("select","e",0x2000),("start","s",0x1000),("up","u",0x800),("down","d",0x400),("left","l",0x200),("right","r",0x100),
           ("A","a",0x80),("X","x",0x40),("L","q",0x20),("R","w",0x10))

def Held(r): return struct.unpack_from("<4H",r.memory,0x300)

def Pads(work):
    for name,letter,bit in BUTTONS:
        got = Held(Run(work,Cartridge(AUTO,nmi = "nmi"),20,"-press","5:" + letter))
        Check("Pads : " + name,got == (bit,0,0,0),str(got))
    got = Held(Run(work,Cartridge(AUTO,nmi = "nmi"),20,"-press","5:ar/bl 12:-/bl"))
    Check("Pads : the second, and letting go of the first",got == (0,0x8200,0,0),str(got))
    Check("Pads : not left and right at once",Held(Run(work,Cartridge(AUTO,nmi = "nmi"),20,"-press","5:lr"))[0] == 0)
    code = "lda #1 : sta $4016 : lda $4017 : sta $310 : stz $4016 : ldy #0\nrow: lda $4017 : sta $320,y : iny : cpy #16 : bne row\nstz $4201 : ldy #0\nrow2: lda $4017 : sta $330,y : iny : cpy #16 : bne row2"
    m = Run(work,Cartridge("ldx #0 : lda #8\nlong: dex : bne long : dec a : bne long\n" + code),70,"-port2","tap","-press","1:-/b/y/e/s").memory
    bits = [ sum(((m[a + i] >> b) & 1) << (15 - i) for i in range(16)) for a in (0x320,0x330) for b in (0,1) ]
    Check("Pads : four on the second port",m[0x310] & 3 == 2 and bits == [ 0x8000,0x4000,0x2000,0x1000 ],str([ hex(b) for b in bits ]))

def Control(work):
    import control
    with open(os.path.join(work,"p.sfc"),"wb") as f: f.write(Cartridge(AUTO + " : inc $340",nmi = "nmi"))
    mouse = "jmp main\nnmi: sep #$20\nbusy: lda $4212 : and #1 : bne busy : rep #$30 : lda $4218 : sta $300 : ldy #16\nbits: lda $4016 : lsr a : rol $302 : dey : bne bits : lda $302 : beq still : sta $304\nstill: rti\n.a8\nmain: lda #$81 : sta $4200"
    with open(os.path.join(work,"m.sfc"),"wb") as f: f.write(Cartridge(mouse,nmi = "nmi"))
    with socket.socket() as s: s.bind(("127.0.0.1",0));port = str(s.getsockname()[1])
    p = subprocess.Popen([ PROGRAM,"-storage",work,"-headless","-control",port ],stdout = subprocess.DEVNULL,stderr = subprocess.DEVNULL)
    try:
        for _ in range(50):
            time.sleep(0.1)
            try: socket.create_connection(("127.0.0.1",int(port)),1).close();break
            except OSError: pass
        link = control.Link("tcp:127.0.0.1:" + port)
        def Read(a,n = 1): return control.ReadMemory(link,a,n)
        link.Command("CART","/p.sfc".encode().hex());link.Command("RESUME");time.sleep(0.3)
        for keys,want in (("52",0x800),("1B",0x80),("1D",0x8000),("04",0x4000),("16",0x40),("14",0x20),("1A",0x10),("28",0x1000),("2C",0x2000),("",0)):
            link.Command("KEYS","0",*([ keys ] if keys else []));time.sleep(0.15)
            seen = struct.unpack("<H",Read(0x7E0300,2))[0]
            Check("Key {0}, through control.py".format(keys or "none"),seen == want,hex(seen))
        answer = link.Command("CART").split(" ")
        Check("The cartridge that is in",bytes.fromhex(answer[0]) == b"/p.sfc",str(answer))
        before = Read(0x7E0340)[0]
        link.Command("RESET","1");time.sleep(0.3)
        Check("The reset button leaves the memory",Read(0x7E0340)[0] == before + 1)
        link.Command("CART","/m.sfc".encode().hex());link.Command("PORT","0","1");time.sleep(0.3)
        Check("The mouse says what it is",Read(0x7E0300)[0] & 15 == 1,Read(0x7E0300,2).hex())
        link.Command("MOUSE","14","FFF6","1");time.sleep(0.3)
        got = Read(0x7E0304,2)
        Check("How far it has moved",got[0] == 10 and got[1] == 0x80 | 5,got.hex())
        Check("Its button",Read(0x7E0300)[0] & 0xC0 == 0x40)
    finally: p.terminate();p.wait()

def Games(where):
    for name in sorted(n for n in glob.glob(os.path.join(glob.escape(where),"*")) if n.lower().endswith((".sfc",".smc",".zip"))):
        with tempfile.TemporaryDirectory() as work:
            shot = os.path.join(work,"shot")
            r = subprocess.run([ PROGRAM,"-storage",work,"-headless","-speed","0","-frames","600","-load",name,"-screenshot",shot ],stdout = subprocess.DEVNULL,stderr = subprocess.DEVNULL)
            data = open(shot,"rb").read()[15:] if r.returncode == 0 and os.path.exists(shot) else b""
            colours = len({ data[i:i + 3] for i in range(0,len(data),9) })
            Check(os.path.basename(name),r.returncode == 0 and colours > 2,"{0} colours".format(colours))

if __name__ == "__main__":
    os.environ.update(SDL_VIDEODRIVER = "dummy",SDL_AUDIODRIVER = "dummy")
    for part in (Processor,Time,Copying,Picture,Sound,Maps,Files,Pads,Control):
        with tempfile.TemporaryDirectory() as work: part(work)
    if len(sys.argv) > 1: Games(sys.argv[1])
    print("{0} wrong".format(wrong))
    sys.exit(wrong != 0)
