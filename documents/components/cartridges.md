# Cartridges, and the chips in them

`_FindOut()` in `snes_cart.c` looks at the three places where a header can be, and gives each points for what looks right. `CARMap()` then fills the pages.

## A chip

It is a `CARCHIP` in `chips[]`, in the order of the `CHIP_` names. Any part of it can be `NULL`.

| | |
| --- | --- |
| `reset` | When it is turned on |
| `read` `write` | An address that isn't in the pages. -1, or `false`, is that it isn't the chip's |
| `run` | Up to a time, several times in each line |
| `fetch` | A byte that DMA is reading. -1 is as usual |
| `map` | After `CARMap()`, to change the pages |

A `write` to `420B` says that a DMA channel is starting. `MCHCartInterrupt()` is its interrupt.

## Those that are here

| | | |
| --- | --- | --- |
| DSP-1 | `snes_dsp1.c` | Sums, for things in three dimensions. Each command is worked out as one, not by running the chip's program |
| DSP-2 | `snes_chips.c` | The same, for Dungeon Master's pictures |
| Super FX | `snes_gsu.c` | A processor that draws. All its instructions, with its cache and how long its memory takes |
| SA-1 | `snes_sa1.c` | A second 65C816 at 10.7MHz, with DMA, sums, a timer and 2K. It is `c816_execute.h` included again |
| CX4 | `snes_cx4.c` | Capcom's processor. Its program is run all at once, so it never seems busy |
| S-DD1 | `snes_chips.c` | Pictures that are unpacked as DMA reads them |
| OBC1 | `snes_chips.c` | It puts together two bits for each object |

DSP-3, DSP-4, S-RTC, SPC7110, ST010, ST011 and ST018 are known by name, and the cartridge is started without them.

## Things that need care

- While the Super FX has the ROM, the main processor gets odd bytes from it. Games wait in the memory.
- The SA-1's vectors are always in its registers. The main processor's two can be (`SA1MainVector()`).
- The SA-1 is brought up to date when the main processor reads its registers or 2K, but not for the battery's memory, which is in the pages. That is right to a part of a line.
