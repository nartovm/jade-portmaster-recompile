# Changes

## The Sands of Time 0.8 — 30 December 2026

The first public version, and the first game of the repository.

- One command from the image of your own Xbox disc to a PortMaster port: on Windows
  with an archive that has everything in it but the game, on Ubuntu 26.04, or in a
  container on any other Linux. All three make the same program, to the byte.
- 640×480 with full glow and shadows, 28 to 59 frames a second depending on the
  room, on an R36S with Arch R 3.2.0 and a small heat sink.
- Objects behind walls, off the screen or turned away are left out before the game
  spends time on them. An effect that fills a hall, or an object whose box in
  the game's data is wrong, no longer fools the search.
- Fewer stops in the first seconds of a room. Its textures are unpacked on three cores
  at once, and SDL no longer moves the ones that stay from block to block meanwhile.
- An even pace: water, flames and swinging ropes move at the speed of the Xbox at any
  frame rate.
- Textures of the last room no longer stay on the walls of the next one, and stains
  and other flat decorations no longer flicker on the surface under them.
- Sound costs less where many voices play at once, every sample the same as before.
- Repainting a waiting picture keeps the chosen VSync instead of rebuilding the
  display's images twice.
- Letters and button pictures at twice the size, redrawn on the console from the
  disc's own.
- Films have a player of their own and play at their full speed; A + X leaves any of them.
- ROCKNIX from December 2026 works too, a little slower than Arch R. Its driver counts
  the way of the sticks in other units; the port turns them into those of Arch R, so the
  Prince runs where he only walked.
- The first start prepares about 1300 shaders with a counter on the screen, so play
  does not stop for them. The list has no program of the game in it: those come from
  your own disc.
- The buttons go by their letters also where PortMaster does not find the pad.
  Choosing another one in the menu makes two actions trade places, and a stick can no longer be taken from walking
  by accident.
- *Port Settings* in the game's own menu has everything about the picture. The
  second page of the same settings, over the game, is gone; L3 + R3 only shows the
  frame counter.
