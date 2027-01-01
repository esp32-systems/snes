#!/usr/bin/env python3
# *******************************************************************************************
# *******************************************************************************************
#
#       Name :      machine.py
#       Purpose :   What belongs to the SNES in control.py.
#       Date :      27th December 2026
#       Author :    Paul Robson (paul@robsons.org.uk) and claude.ai
#
# *******************************************************************************************
# *******************************************************************************************
#
#       control.py is the same in every emulator. The settings, and what they do, are at its start.
#
# *******************************************************************************************
# *******************************************************************************************

from control import *

NAME = "the SNES"
GREETING = "SNESCONTROL"
ROMS = "snes"
ROM_DIRECTORY = "/software/snes"
HAS = "try turbo sound network profile load joy"
REGISTERS = [ "A","X","Y","S","D","DBR","P","E","PC" ]
REGISTER_ROW = 9
FLAGS = ("P","NVMXDIZC")
ADDRESS_DIGITS = 6
JOYSTICK = { "r":0x10,"l":0x20,"x":0x40,"a":0x80,"right":0x100,"left":0x200,"down":0x400,"up":0x800,"start":0x1000,"select":0x2000,"y":0x4000,"b":0x8000 }
PLAYERS = { "1":"0","2":"1","3":"2","4":"3","5":"4" }
MEMORIES = { "video":("PEEKV",None,"the picture's 64K"),"colours":("PEEKC",None,"its 512 bytes of colours"),"objects":("PEEKO",None,"its 544 bytes of objects"),
             "ppu":("PEEKP",None,"what was written to 2100-213F"),"sound":("PEEKS",None,"the sound processor's 64K"),"voices":("PEEKD",None,"the sound chip's 128 registers") }
START_DIRECTORY = "/software/snes"
REGIONS = [ "auto","ntsc","pal" ]
KINDS = [ "pad","mouse","tap","scope","none" ]

@Command("cart [name | -]","what cartridge is in, and what it is, or change it","media",(0,1))
def Cart(link,storage,words,args):
    name,what,problem = (link.Command("CART",*[ Given(w) for w in words ],timeout = 60) + "  ").split(" ")[:3]
    ShowIn("cartridge",Text(name) + " (" + Text(what) + ")" if name not in ("","-") else "")
    if problem not in ("","-"): print(Text(problem))

@Command("start <file>","put in a cartridge that is on the storage, and start it","media",(1,1))
def Start(link,storage,words,args):
    link.Command("CART",Name(words[0]),timeout = 60)

@Command("reset [button]","turn it off and on, or press its reset button",words = (0,1))
def Reset(link,storage,words,args):
    if words not in ([],[ "button" ]): raise ControlError("usage : reset [button]")
    link.Command("RESET",*([ "1" ] if words else []))

@Command("region [auto | ntsc | pal]","show or set which machine it is (auto : as the cartridge says)",words = (0,1))
def Region(link,storage,words,args):
    if words and words[0].lower() not in REGIONS: raise ControlError("usage : region [auto | ntsc | pal]")
    wanted,isPAL = link.Command("REGION",*[ str(REGIONS.index(w.lower())) for w in words ]).split()
    print(("PAL" if int(isPAL) else "NTSC") + (", as the cartridge says" if REGIONS[int(wanted,16)] == "auto" else ""))

@Command("port <1 | 2> [pad | mouse | tap | scope | none]","show or set what is plugged in (tap : four pads, scope : the Super Scope)","input",(1,2))
def Port(link,storage,words,args):
    if words[0] not in ("1","2") or (len(words) > 1 and words[1].lower() not in KINDS): raise ControlError("usage : port <1 | 2> [{0}]".format(" | ".join(KINDS)))
    print(KINDS[int(link.Command("PORT",str(int(words[0]) - 1),*[ str(KINDS.index(w.lower())) for w in words[1:] ]),16)])

@Command("mouse <across> <down> [left] [right]","move the mouse, or the Super Scope, by this many (less than 0 : left or up), and press its buttons for a moment","input",(2,4))
def Mouse(link,storage,words,args):
    buttons = [ w.lower() for w in words[2:] ]
    if any(b not in ("left","right") for b in buttons): raise ControlError("usage : mouse <across> <down> [left] [right]")
    link.Command("MOUSE",*[ "{0:X}".format(int(w) & 0xFFFF) for w in words[:2] ],str(("left" in buttons) + 2 * ("right" in buttons)))
    if buttons:
        time.sleep(0.15)
        link.Command("MOUSE","0","0","0")

@Command("regs [reg=value ...]","show the registers, or change them (A X Y S D DBR P E PC)","memory",(0,MANY))
def Registers(link,storage,words,args):
    SetRegisters(link,words)
    ShowRegisters(link,link.Command("REGS").split())
