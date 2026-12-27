# ROMs, and games

**It needs no ROMs.** The console has one, 64 bytes that start the sound's processor. Here that is a program of its own, which does the same. The DSP-1, DSP-2 and CX4 chips in cartridges have ROMs too, and they aren't needed either.

No games are here, and none can be. Nearly all are still somebody's, even if they can't be bought. Some new ones, called homebrew, are free, and say so where their authors have put them.

## The files it takes

| | |
| --- | --- |
| `.sfc` | The usual one : what is in the cartridge, and nothing else |
| `.smc` `.swc` `.fig` | The same, perhaps with 512 bytes in front that a copier put there. They are ignored |
| `.zip` | With one of those in it. The first is used |

Not `.7z`. A file can be up to 12M.

It works out from the file what kind of cartridge it is, what chip is in it and which country it is for. It doesn't mind if the name is wrong.

**If a game shows nothing, or rubbish, try another copy of it.** One with `[!]` in its name is usually right.
