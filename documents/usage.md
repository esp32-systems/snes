# Using it

It is a Super NES, or a Super Famicom : a 65C816 at up to 3.58MHz, two picture chips, and a sound chip with a processor of its own.

## On a PC

```
make -C source/snes emulator
build/snes -load game.sfc
```

It needs a C compiler, CMake and SDL3. `build/snes --help` lists the options.

| | |
| --- | --- |
| `<file>` | Start this file, from anywhere on the PC. It can be before or after the options |
| `-start <file>` | A cartridge on the storage |
| `-load <file>` | One from anywhere on the PC |
| `-region <r>` | `auto`, `ntsc` or `pal` |
| `-shape <n>` | Pixels : 0 square, 1 as wide as a television's |
| `-port1 <kind>` | What is plugged in : `pad`, `mouse` or `none` |
| `-port2 <kind>` | `pad`, `mouse`, `tap` (four pads), `scope` (the Super Scope) or `none` |
| `-hide <n>` | Don't draw some of the picture : 1, 2, 4 and 8 are the backgrounds, and 16 the objects |
| `-turbo` | The processor as fast as there is time for |
| `-speed <n>` | Times real speed, 1 to 16. 0 is flat out |
| `-press <text>` | Hold pads' buttons, for tests. `--help` has an example |
| `-frames <n>` `-screenshot <file>` `-shots <n> <file>` `-dump <file>` `-dumpppu <file>` `-samples <file>` `-state` | Run for so long, then save the picture (or one each n frames), the memory, the picture chips' memory or the sound, or say where it is |
| `-storage <dir>` `-headless` `-control [port]` `-debug` | Where the "SD card" is, no window, `control.py`, and start in the debugger |

## Starting a game

A game is a `.sfc` or `.smc` file, or a `.zip` with one in it : [roms.md](roms.md). On the board's SD card, put them in `/software/snes`. On a PC, they can be anywhere below the directory that it is started from, which is its "SD card".

If there isn't one in, it shows a list to choose from. After that Ctrl-F11 opens the menu, and "Cartridge" has the same list. A letter goes to the next name that starts with it. The game that was in is there again the next time.

## The pads

| | The keyboard | Or | A USB gamepad |
| --- | --- | --- | --- |
| Direction | Arrows | I J K L | Its pad, or left stick |
| B | Z | X | The bottom button |
| A | X | C | The right button |
| Y | A | S | The left button |
| X | S | D | The top button |
| L and R | Q and W | Q and E | The shoulder buttons |
| Start | Return | Return | Menu, or Start |
| Select | Space | Space | View, or Back |

"Keys" in the menu chooses between the two, or none. The keyboard is player 1. So is the first USB gamepad, and both work. The second gamepad is player 2, and with four pads on the second port there can be five players.

**The mouse** : choose "mouse" for the port that the game wants, usually the first. Mario Paint needs it.

**The Super Scope** goes in the second port, and the mouse points it. The left button fires, the right one is its cursor button, T is its turbo switch and P its pause.

## The emulator's own keys

| | |
| --- | --- |
| Ctrl-F11 | The menu |
| Scroll Lock | The debugger |
| Ctrl-Escape | Turn it off and on |
| Ctrl-F1 | Its reset button |
| Ctrl-F12 | Turbo |

## The menu

Arrow keys move and change, and Return chooses. What you choose is kept in `snes.cfg`, which is in `/software/snes` on the board.

- **Television** : NTSC is America's and Japan's, 60 pictures a second. PAL is Europe's, 50. "Automatic" is as the cartridge says.
- **Pixels** : square, or as wide as a television's. They were wider than they were high.
- **Keys**, **First port** and **Second port** : as above.
- **Turbo** gives the processor all the time that there is. Games that slow down when there is much to draw may not. It can upset one that counts on the processor's speed.
- **Volume**, and **Speed**.

## Saving

A cartridge with a battery saves in `/software/snes/saves`, in `game.srm` for `game.sfc`, about a second after the game has saved. Delete it to forget what is in it.

A game that uses passwords doesn't save.

## The debugger

Scroll Lock stops it, and shows the instructions, registers and memory. Its keys are the same in all of these emulators.

| | |
| --- | --- |
| Scroll Lock | Stop, and go on |
| F5 or Escape | Go on |
| F7, F8 | One instruction, or over a `jsr` or `jsl` |
| F9 | A breakpoint at the address at the top, or none |
| F1 | Its reset button |
| F2 | Back to the PC |
| 0 to 9, A to F | Type the address of the instructions. With Shift, of the memory |
| Up, Down | The memory shown, a screenful back or on |
| F3 | Memory that the processor can't see. Again : the next kind, and then as it sees it |
| F4, F6 | With F3, the page before, and after |
| F10 | The other processor : the 65C816, or the sound's SPC700 |
| Tab | Hold it to see the game |

F3's kinds are `VIDEO` (the picture's 64K), `COLOURS`, `OBJECTS`, `SOUND` (the SPC700's 64K) and `VOICES` (the sound chip's registers). The Super FX's, SA-1's and CX4's own instructions aren't shown.

| | |
| --- | --- |
| `LN` `HC` | The line, and how far across it is, 0 to 340 |
| `MD` | The picture's mode, and `+` if background 3 is in front in mode 1 |
| `BRT` | Its brightness, 0 to F. 80 or more : it is off |
| `INT` | What is in `4200` : 80 the interrupt at the end of the picture, 30 the timer's, 1 the pads |
| `SCR` `MA` | What is shown on the main and other screen, and the colour maths (`2131`) |
| `DMA` `HD` | The channels that are copying, and those that do each line |
| `SPC` `IO` | Where the sound's processor is, and the first byte that it sends |
| `CY` | Cycles since this frame began, of the 21.477MHz clock. An instruction's cycles are 6, 8 or 12 of those |

## Controlling it from the PC

`source/scripts/control.py` controls the emulator from a PC while it runs : the board, over its USB-C cable, or with `-r` the PC version, if that was started with `-control`. In the Windows and Linux downloads it is beside the emulator, as `control.py`, and needs Python 3. It copies files, starts games, presses buttons, moves the mouse, takes pictures, reads and changes memory, and measures the speed. [control.md](control.md) has all its commands, as `-h` does.

## The launcher

On a board with the launcher, which keeps several systems in its flash, **Shift-Pause goes to the launcher's menu**, and so does Ctrl-Alt-AltGr with Shift. The machine is stopped at once, as when the board is reset. Without the launcher it does nothing.
