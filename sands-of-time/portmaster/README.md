## Notes

This port was built on your own computer from the image of your own Xbox disc.
It contains the game's code and, in `gamedata`, the game's files: keep it to
yourself.

It needs Vulkan from Arm's Mali driver, a Wayland desktop, PulseAudio or
PipeWire, glibc 2.38, two sticks and 1 GB of memory. It was made for the R36S
with Arch R 3.2.0 and has not been tried anywhere else. The file
`VERSION` says which one this is.

Your saves and settings are in `sandsoftime/conf`. An update leaves them alone.
If something goes wrong, `log.txt` and `conf/logs` say what.

Thanks to the reSOT contributors for rePOP, the port this one grew from, to
sp00nz for xboxrecomp, which translates the code, and to the authors of xemu
for the model of the Xbox's sound chip.

## Controls

The four buttons have their places on the Xbox pad, whatever letters the console
prints on them. In the game, *Port Settings → Controls* assigns every action anew.

| Button | Action |
|--|--|
| Left stick | Move |
| Right stick | Camera; pressed, back behind the Prince |
| B, the lower button | Jump, confirm |
| Y, on the left | Sword |
| X, the upper one | Dagger |
| A, on the right | Cancel, let go |
| R2 | Special: run along a wall, block |
| L2 | Turn time back |
| L1 | The wide view |
| R1 | Look through the Prince's eyes |
| Start | Pause |
| L3 + R3 | Show or hide the frame counter |
| Select + Start, held for a second | Leave the game |

## Compile

The README of the folder `sands-of-time` in the repository says how.
