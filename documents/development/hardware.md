# The hardware

From Martin Korth's "fullsnes", and the test programs.

| | NTSC | PAL |
| --- | --- | --- |
| The master clock | 21.477272MHz | 21.281370MHz |
| A line | 1364 of it, 340 dots | The same |
| Lines | 262 | 312 |
| Pictures a second | 60.1 | 50.0 |

A cycle of the 65C816 is 6, 8 or 12 of the clock : 3.58MHz inside itself, for the picture chips' registers and for quick ROM, 2.68MHz for the memory and most ROM, and 1.79MHz for the pads. 224 lines are seen, or 239. 40 clocks of each line go on refreshing the memory. DMA is 8 for each byte.

The sound has its own crystal : 1.024MHz for the SPC700, and 32000 samples a second.

| | |
| --- | --- |
| `7E0000` | 128K of memory. The first 8K is also at 0 in banks `00` to `3F` and `80` to `BF` |
| `2100` | The picture chips' registers |
| `2140` | Four bytes to and from the sound's processor |
| `4200` | Interrupts, sums, the pads, and DMA from `4300` |

| Cartridge | |
| --- | --- |
| LoROM | 32K in each bank, at `8000`. Memory at `700000` |
| HiROM | 64K in each bank from `C0`, and the top halves in the others. Memory at `206000` |
| ExHiROM | HiROM of more than 4M |

The picture chips have 64K, 256 colours and 128 objects. The sound chip shares its processor's 64K.
