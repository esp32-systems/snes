# The tests

`python3 source/tests/snes/run.py` needs `build/snes`, and nothing else. GitHub runs it too. Its programs are in it, and `assembler.py` makes cartridges of them. It checks :

- The processor, and its sums chip.
- The length of a line and frame, and when interrupts come.
- DMA and HDMA.
- The picture : modes, scrolling, objects, windows, colour maths, mosaic.
- The sound : pitch, volume and envelopes.
- Cartridges : LoROM, HiROM, ExHiROM, their memory, the DSP-1, SA-1 and Super FX.
- Files : saving, `.zip`, copiers' headers, and rubbish.
- Every button, the mouse, reset, and the keys through `control.py`.

With a directory, it then runs each cartridge there, and checks that it draws something.

## The processors

`make` in `source/components/cpu65816/test` and `source/components/spc700/test`. The first time, it fetches the tests. All should pass, with the right cycles.

## Games

```
build/snes -headless -speed 0 -frames 3000 -load game.sfc -press "150:s 158:-" -shots 730 'shot%.ppm' -state
```

`-state` says where both processors are, which is the first thing to look at if one is stuck.
