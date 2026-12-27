# The machine

| | |
| --- | --- |
| `snes_memory.c` | The memory, the 65C816, the registers from `4200`, DMA and HDMA, interrupts, and what happens when in a line |
| `snes_run.c` | Frames at the right speed, in step with the display if it can be |
| `snes_video.c` | The picture, from the picture chips to the display, on the board's other core |
| `snes_sound.c` | The sound, to the display's 48000Hz |
| `snes_pads.c` | Pads, the four pads' adapter, mouse and Super Scope |
| `snes_cart.c` | Files, what a cartridge is, its map, and saving |
| `snes_dsp1.c` `snes_gsu.c` `snes_sa1.c` `snes_cx4.c` `snes_chips.c` | [cartridges.md](cartridges.md) |

## Time

It is all in cycles of the 21.477MHz clock. A line is 1364, and a frame 262 or 312 lines. An instruction's cycles are 6, 8 or 12 of those, by where it reads.

Each line is run in parts, as in `MCHRunFrame()` : to where the picture chips read their registers, to the memory's refresh, to HDMA, and to the end. The picture is drawn a line at a time, so a register that is changed in the middle of a line changes the next. The sound's processor is run at the end of each line, and when the main one reads or writes it.

The timer's interrupt is at its dot. The one at the end of the picture is raised 12 clocks after its flag (`NMI_AT`), and an instruction that began before the flag and reads after it sees it (`blankAt`). Both matter : games wait for that flag with the interrupt on, Lagoon and Street Fighter Alpha 2 among them.

## Memory

`mchReads` and `mchWrites` have an entry for each 8K. `base` is where it is, less the address, or 0 if something has to look : the registers, a chip, or nothing. `cost` is how many clocks a byte takes.

## The board

- Core 0 has the processors, and core 1 the picture, which is drawn from a copy of what changed.
- **Code can only run from 183K of the internal memory, and nearly all of that is used** (ESP-IDF's memory allocator was moved out to make room). If the build says `discards section`, it is full. The 65C816, `snes_memory.c`, `snes_video.c`, `ppu_draw.c` and the Super FX are there. The SPC700, sound chip, picture's registers and SA-1 run from the slower memory, by its cache.
- If the board's build says "discards section", that is full. Take `KEEPINRAM` off something that isn't busy.
