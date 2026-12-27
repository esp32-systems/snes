# What it was checked with

Most of it is on the PC. What was measured on the board is next.

## On the board

On 27th December 2026.

| | Speed | Pictures drawn a second |
| --- | --- | --- |
| Super Mario Kart, in a race | Full | 60 |
| Super Mario RPG (SA-1) | Full | 60 |
| Super Mario World | Full | 56, and about 30 where there is most to draw |
| Star Fox (Super FX) | 82 to 85% | About 23 |

- Super Mario World was measured before another picture was let start while the last lines of the one before are still being drawn. It hasn't been measured since.
- The sound at less than full speed was only tried in a simulation, from 55% to 100% : there are no gaps after the first moment, and the pitch is steady.

## The processors

| | |
| --- | --- |
| 65C816 | 157000 single step tests, all right, with the right cycles |
| SPC700 | 80467, the same |
| Nintendo's SNES Test Program | Its electronics test passes. Its others weren't tried |
| `source/tests/snes/run.py` | All right |

## The games

They are the owner's, all American, and none are here. Each was run for 2920 frames, while Start and the buttons were pressed, and four pictures were kept.

- **Of 741 files, 702 drew a picture that changed, and wasn't black at the end.** The pictures were looked at, and are right.
- 35 more had a black picture at the end, as something was changing then, and others before it.
- Relief Pitcher wasn't stuck : it wants B, and works.
- The SNES Test Program was waiting at its menu.
- M.A.C.S. wants a rifle that isn't here.
- Top Gear 3000 has a DSP-4, which isn't here.

The other 19 with chips were run for 9320 frames. All work but F1 ROC II, which has an ST010. With those in the 741, that is Super FX : 9 files, SA-1 : 6, CX4 : 2, and one each of S-DD1, DSP-2 and OBC1, besides the DSP-1's. 24 later versions of games were run too, and all work.

"Work" means that they were started, and mostly played for a minute or two by a script. Nobody has finished one.

## Other things

- The Super Scope : Super Scope 6, Yoshi's Safari, X Zone and Metal Combat see its buttons, and the first, second and last see where it points.
- The sound was measured in six games : it is there, and never too loud.
- Every command that is only in this `control.py`.

## Not tried

- PAL games, and Japanese ones. The PAL machine is only checked by `run.py`.
- A real mouse, gamepads, and five players.
