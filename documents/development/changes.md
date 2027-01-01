# Changes

## 1st January 2027 : version 1.4

- **Ctrl-F11 opens the menu**, and closes it. It was Print Screen, which Windows and Linux use for a picture of the screen. Print Screen is now an ordinary key.
- **The Windows and Linux downloads have `control.py`**, which works the emulator from a script or the command line. It needs Python 3. `control.md` has its commands.
- `install.md` explains the launcher, which keeps several emulators on the board.

## 1st January 2027 : version 1.3

- **On the SD card, everything but the ROMs is in `/software/snes`**, which was `/snes`. Move yours, or it won't find them. That is the games, the disks, and the settings. The ROMs stay in `/systems/roms/snes`.
- **On the PC, a file is started by its name by itself**, as the last thing on the line. `-start` is for one on the storage. `usage.md` has them.
- The parts that the emulators have in common are in one place, https://github.com/esp32-systems/components, as `source/shared`. Nothing is different to use. A `git clone` needs `--recurse-submodules`, or the first `make` fetches it.

## 29th December 2026 : version 1.2

- **A quick tap of Scroll Lock always stops it for the debugger**, and quick taps of the debugger's own keys work too. One that was let go before the debugger looked was missed.
- **Games on the SD card are looked for in `/snes`**, not `/roms/snes`. Move yours, or it won't find them.
- **The network code follows a page that has moved on the PC too**, as it does on the board. Nothing here opens pages yet.
- **The lists of files show everything.** What can't be used here is grey, after the rest.

## 28th December 2026 : version 1.1

- **Shift-Pause goes to the launcher's menu**, and so does Ctrl-Alt-AltGr with Shift, on a board that has the launcher.

## 27th December 2026 : version 1.0

- **The first version.** A Super NES, NTSC and PAL : both processors, the picture in all its modes, the sound, what games save, one to five pads, the mouse, the Super Scope, a menu and a debugger.
- Cartridges with a DSP-1, DSP-2, Super FX, SA-1, CX4, S-DD1 or OBC1 in them work.
- On the board, most games run at full speed. Those with a Super FX don't, and their sound is played as slowly as they run.
- The debugger's `CY` counts from the start of the frame. It has the same keys as the other emulators'.
