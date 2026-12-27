# Where it has got to

For whoever picks this up. Read it first, then `plans.md`.

**It works on the PC, and on the board**, where games with a Super FX are too slow : `../limits.md`. `../validation.md` has what became of 741 games.

## The rules

- `/aux/systems/common/reference.md` is how everything is done here.
- **The board isn't yours.** The owner has to say, each time.
- **No games are in the repository, nor pictures of them.** The owner's are for testing only.
- Other emulators may be run to compare with. Their source isn't copied.

## Things that would catch you out

- On the board, the 64K of video memory is taken first, before anything else, or there isn't that much in one piece. 56K of internal memory is left for the SD card, USB and network (`FAST_LEFT` in `common.c`) : with less, the card can't be opened.
- The Super FX is run 8 lines ahead of the main processor. In step with it, it did about 15 instructions at a time, and was slower.
- The internal memory for code is nearly full on the board : `../components/snes.md`. Compile for it after adding to the processor or picture.
- The picture is drawn on the board's other core, and on the same one on the PC. A fault in the queue between them only shows on the board.
- A game that is black in one picture isn't wrong. Take several, at times that don't keep step with the buttons that are pressed : `-shots 730`.
- A change of a few clocks to when interrupts happen can stop games that wait for the flag in `4210`. Run a lot of them after one.
- `-press` : `e` is select, `s` is start, `q` and `w` are L and R.
