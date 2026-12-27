# Sources

| Source | |
| --- | --- |
| "fullsnes", by Martin Korth | Everything about the machine, and the chips in cartridges |
| The single step tests of the 65C816 and SPC700, by Tom Harte and others | What each instruction does, and its cycles. They aren't here : `make` fetches them |
| Nintendo's SNES Test Program | When interrupts happen. It isn't here |
| The games themselves | Whether it is right |

## Code from the owner's other projects

| | |
| --- | --- |
| The other emulators here | Everything that isn't below |
| `neo6502` | The debugger's screen |

`cpu65816`'s core, `spc700`, `ppu`, `sdsp` and `snes` are new.

## Code by others

| | |
| --- | --- |
| `display/src/lt8912b.c`, `esp_lcd_lt8912b.h` | Espressif's HDMI bridge driver, Apache 2.0 |
| `common/src/font.c` | From the Neo6502 firmware, MIT |
| `storage/src/usbkey.c` | By Veselin Sladkov and the owner. It has no licence notice |
| TinyUSB, ESP-IDF, esp_codec_dev | Downloaded when building |

**The licence is MIT** (`LICENSE`), with the parts by others in `NOTICE`.
