# control.py

`source/scripts/control.py` controls the emulator from a PC, while it runs. It is the same for all of these emulators. What is only for this one is in `machine.py`, beside it.

- **The board** is controlled through its USB-C port, the one that it is programmed by. It needs pyserial (`pip install pyserial`). `--port` is for a port that isn't /dev/ttyACM0. The board's log is off while it talks.
- **The PC version** has to have been started with `-control`. Then use `-r`, or `--port tcp:localhost:<port>` for another port.

```
python3 source/scripts/control.py <command> ...         the board
python3 source/scripts/control.py -r <command> ...      the PC version
```

`-h` lists the commands. `-t <seconds>` is how long `run` waits, and `-v` shows what is sent.

Numbers are in hex (`$` or `0x` may go before them, `#` for decimal), but counts of frames and seconds are in decimal.

## Files

| Command | What it does |
| --- | --- |
| `ls [dir]` | list the storage (SD card) |
| `get <file> [local]` | copy a file from the storage |
| `put <local> ... [file\|dir/]` | copy a file to the storage, or several into a directory |
| `rm <file> ...` | delete files, or empty directories |
| `mv <old> <new>` | rename a file |
| `mkdir <dir>` | make a directory |
| `roms [local dir]` | put the ROMs in /software/snes (from build/roms/snes) |

## Disks, tapes and cartridges

| Command | What it does |
| --- | --- |
| `cart [name \| -]` | what cartridge is in, and what it is, or change it |
| `start <file>` | put in a cartridge that is on the storage, and start it |
| `try <local>` | copy a file from the PC to the storage, and start it |

## The machine

| Command | What it does |
| --- | --- |
| `reset [button]` | turn it off and on, or press its reset button |
| `pause` | stop it |
| `resume` | and let it go on |
| `run <frames>` | run that many frames (in decimal), then pause |
| `status` | paused or not, and the frame count |
| `speed [n]` | show or set the speed : 1-16 times, 0 flat out |
| `bench [seconds]` | run flat out for a time (default 10) : its speed |
| `cores [seconds] [speed]` | what each core is doing (default : 10 seconds, real speed) |
| `region [auto \| ntsc \| pal]` | show or set which machine it is (auto : as the cartridge says) |
| `turbo [0 \| 1]` | the CPU faster than the real one |
| `sound` | what was played in the last 10ms |
| `network` | its state, and its address |
| `profile [core] [lines]` | where the board's time goes, by function or line, over 2 seconds |

## Memory and registers

| Command | What it does |
| --- | --- |
| `peek [video \| colours \| objects \| ppu \| sound \| voices] <address> [count]` | show memory, as the CPU sees it ; video : the picture's 64K ; colours : its 512 bytes of colours ; objects : its 544 bytes of objects ; ppu : what was written to 2100-213F ; sound : the sound processor's 64K ; voices : the sound chip's 128 registers |
| `poke [video \| colours \| objects \| ppu \| sound \| voices] <address> <byte> ...` | change memory |
| `regs [reg=value ...]` | show the registers, or change them (A X Y S D DBR P E PC) |
| `load <local> [address] [go]` | put a program from the PC in memory, and start it there |

## Keys and joysticks

| Command | What it does |
| --- | --- |
| `key <keys> ...` | press keys, one after another. Those joined with + go together (ctrl+shift+a) ; scroll is the debugger's |
| `port <1 \| 2> [pad \| mouse \| tap \| scope \| none]` | show or set what is plugged in (tap : four pads, scope : the Super Scope) |
| `mouse <across> <down> [left] [right]` | move the mouse, or the Super Scope, by this many (less than 0 : left or up), and press its buttons for a moment |
| `joy [player] <moves> ...` | move a joystick : r l x a right left down up start select y b, one after another. Those joined with + go together (left+fire), and left:20 holds it for 20 frames, left:0 until the next |

## The picture

| Command | What it does |
| --- | --- |
| `shot [local]` | save the display, as a PNG file (default shot.png), or a .ppm |

Old words that still work : `cartridge` (cart), `play` (try), `program` (start).

A script can use it too : `import control`, `link = control.Link("tcp:localhost:6565")`, then `control.Run(link,[ "type","hello\n" ])`.
