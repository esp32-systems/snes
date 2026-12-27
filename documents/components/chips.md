# The chips

## `cpu65816`

`c816_execute.h` is the core, and is included by the machine that uses it, with macros for memory. The start of the file lists them. It makes a function for each size of A and of X, so it never asks. `C816_NAME` keeps two of them apart, as the SA-1's is.

`debugger` is the debugger, for this and the SPC700. The machine gives it `DBGSetMachine()` : how to read memory, seven lines of its own, reset, and the clock. A line is names and values with a tab between each, `"LN\t%d\tHC\t%d"`. `DBGNewFrame()` says that a frame begins, for the cycles that it shows.

`make` in its `test` directory runs the single step tests.

## `spc700`

The sound's processor, with its three timers and four ports, and the 64 bytes that start it, which are its own. `make` in `test` runs its tests.

## `ppu`

`ppu_ports.c` is what the processor sees of the two picture chips, and `ppu_draw.c` makes a line : all eight modes, windows, colour maths, mosaic, 512 dots across and interlace. They are apart because the drawing is on the board's other core.

## `sdsp`

The sound chip : eight voices, their envelopes, noise, one changing another's pitch, and the echo. It works a sample at a time, and is brought up to date when its registers are used.
