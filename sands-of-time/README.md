# Prince of Persia: The Sands of Time on the R36S

The Xbox game of 2003 as a PortMaster port, built by you from your own disc. It
runs at the Xbox's own 640×480 with full glow and shadows, in English and the
other languages of the disc.

| On the console | Frames a second |
|---|---|
| Title screen, main menu | 59 |
| A small room | 58 |
| Three larger rooms, one of them with a fight | 42 to 45 |
| The heaviest rooms: the reservoir, a fight in the library | 26 to 36 |
| After an hour of play, the console at 80 °C and more | about a fifth lower |

The Xbox game counts time in steps of 1/30 s. Here every step is as long as the
frame really took, so the game runs at the right speed at any frame rate. The
numbers come from a console with a small heat sink on its chip.

*По-русски: [README.ru.md](README.ru.md)*

## What you need

- **The image of your own disc**, the American Xbox release (NTSC-U): one `.iso`
  of 7 825 162 240 bytes, or a `.zip` with it. The scripts check the game's
  executable and stop at any other edition. How to read a disc into an image
  depends on your drive; this project does not help with that.
- **An R36S** with [Arch R 3.2.0](https://github.com/archr-linux/Arch-R/releases/tag/v3.2.0),
  which has PortMaster. It is the only system the port has been tried on: it
  needs Vulkan and Wayland.
- **A Linux PC** (x86-64) with Ubuntu 26.04 or something very close to it.
  11 GB of disk space besides the image. It uses as many cores as there are
  1.5 GB pieces of memory.

## Build it

```sh
sudo apt-get install clang-21 lld llvm-21-dev pkgconf e2fsprogs curl unzip \
    xz-utils patch git rsync python3-pip
./build.sh "/path/to/your disc.iso"
```

It takes about four minutes on 14 cores, plus the download of Arch R's image,
1.6 GB: the game is linked against the libraries of the system it will run on. If
you already have that image, name it as the second argument.

`build.sh` goes through eight steps and says which one it is at. If one fails, run
it again: finished steps are not repeated. Everything stays in this folder.

The result is in `dist/`:

| | |
|---|---|
| `dist/ports/` | the port with the files of your disc, 2.4 GB |
| `dist/sandsoftime.zip` | the port without them, for PortMaster |

Both contain the game's translated code. They are for your console and nobody else's.

## Put it on the console

**With a card reader.** Copy what is in `dist/ports/` into `roms/ports/` on the
card. That is all.

**Over the network.** Turn SSH on in the console's menu (Settings → Network → SSH;
the address and the root password are on the same page), then:

```sh
ssh-keygen -t ed25519 -f ~/.ssh/pop_r36s -N ''
ssh-copy-id -i ~/.ssh/pop_r36s.pub root@ADDRESS
bash toolchain/install.sh ADDRESS
```

The first time it sends everything, later only what is new.

**With PortMaster.** Put `dist/sandsoftime.zip` into `roms/ports/PortMaster/autoinstall`
and start PortMaster. Then copy `dist/ports/sandsoftime/gamedata` into
`roms/ports/sandsoftime/`.

The game appears in the Ports menu as *Prince of Persia The Sands of Time*. Saves
and settings are in `sandsoftime/conf`, and an update leaves them alone.

## Play

| Button | |
|---|---|
| Sticks | move; camera, pressed: back behind the Prince |
| A | jump, confirm |
| X, Y | sword, dagger |
| B | cancel, let go |
| R2 | run along a wall, block |
| L2 | turn time back |
| L1, R1 | the wide view, the Prince's own view |
| L3 + R3 | show or hide the frame counter; held for a second, the port's settings over the game |
| A + X | leave a film or a scene, also one you have not seen yet |
| Select + Start for a second | leave the game |

- The buttons do what their labels say. *Port Settings → Controls* in the main
  menu assigns every action anew.
- *Port Settings → Graphics* has the frame limit, resolution, glow, shadows,
  texture size and filter, and the size of the text, 100 to 140 %. Left and
  Right change a line.
- A room you enter for the first time can stop the picture for a moment: that is
  when its shaders are compiled. The port remembers them, and every later start has
  them ready before the title, in a second or two. After new firmware the same list
  takes a minute and a half once, with a counter on the screen; B skips it.

## What was done

Translated code alone gave 3 to 9 frames a second in the menu. The steps from
there to here:

**The code.** The translator finds the functions of the game and writes each one
as C. Most of the game stays exactly that. On top of it:

| Functions | |
|---|---:|
| found in the game and translated | 14 408 |
| of them, passed through our own compiler passes that keep the Xbox registers and memory addresses in the processor's registers | 13 558 |
| of them, with floating point moved out of the emulated x87 stack | 72 |
| edited one by one: rewritten, repaired or opened to those passes | about 150 |

The rewritten ones are those the game spends its time in: matrix products and
inverses, skeletons, mesh copies, the walk over the objects of a room, sorting of
draws, and the game's own copy of Direct3D, which now hands the renderer finished
records instead of commands for the Xbox's chip. The repaired ones matter as much: the translator had lost 22 comparisons,
and one of them left the camera stuck at a fountain.

**Threads.** The Xbox had one processor. Here the game, the reader of its graphics
commands, the Vulkan encoder, the presentation and the sound each have a thread
of their own, on all four cores.

**Shaders.** The game's pixel combiners become short programs, one for each state
in use, in half precision where that is safe.

**Drawing.** Vertices go to the GPU in the game's own packed formats. Passes are
ordered so that the small Mali-G31 does not load and store the picture more often
than needed, and the last one is drawn straight onto the screen. Objects that
stand behind a wall are left out. Unchanged geometry is noticed by watching the
memory pages, not by reading them.

**Memory of the GPU.** The Mali driver sets 1 GB of addresses aside for its
temporary buffers, and big fights filled it to the last page: the frame rate fell
by a third until the game was closed. The port asks for 4 GB of addresses. That
costs no memory.

**Letters and buttons.** The game keeps them in two small pictures, about one dot
for each dot of the screen, which looks smeared on a 3.5-inch display. The port
redraws both at twice the size, from your disc's own pictures: it looks for the
smoothest edges that still give the original when four dots are averaged. That
takes the console 18 seconds once, beside the title. Text is 20 % larger by
default, and the lines of the menu stand in the middle of the screen.

**Films.** The console's libavcodec decodes them instead of the translated decoder
of 2003, at their full 30 frames a second.

**Glow.** The game's soft light took fifteen passes over the picture in every frame.
Halving a picture and blurring it both ways is now one pass with nine samples,
within 2 of 255 of the original.

**Sound.** The hot parts of the sound chip's model are rewritten. Its threads have a
priority of their own and 63 ms in reserve at the sound server, so a heavy frame
does not cut speech.

## How it is put together

1. `tools/import_disc.py` takes the files out of the disc image and checks them.
2. `toolchain/fetch-game.sh`, `setup.sh` and `build-sdl.sh` get
   [rePOP](https://github.com/FulGerNet/rePOP), the port this one grew from, the
   shader compiler and SDL. Each is pinned and checked.
3. `toolchain/lift.sh` translates `default.xbe` to C.
4. `src/prepare.py` puts our changes into that C and into the runtime. Every change
   checks that the text it replaces is there exactly as expected.
5. `toolchain/game.sh` compiles it all with Clang 21 and the profile in
   `src/sands.profdata.xz`, which only holds how often each function ran.
6. `toolchain/package.sh` makes the PortMaster port.

| Folder | |
|---|---|
| `src/` | the port: runtime, graphics, sound, compiler passes, and a test next to each part |
| `toolchain/` | scripts that download, build, test and install |
| `tools/` | the disc importer |
| `portmaster/` | the launcher and what PortMaster wants to know |
| `local/`, `dist/` | what a build makes; both contain the game and stay out of git |

`bash toolchain/test.sh` runs the tests. Some of them use the translated game, so
build it first.

## What to expect

- It is not a steady 60 frames a second. After 10 to 20 seconds of play the console
  is at 82 °C and slows its processor from 1416 to about 850–1000 MHz. A heat sink
  helps more than any setting.
- All 30 maps of the game's own level list load and run. The whole story has not
  been played through on the console yet.
- Only the R36S with the RK3326 chip has been tried. Clones with other chips need
  their own system image and libraries.
- With the screen off the game stands still, and goes on when you turn it on again.

## Credits

- [rePOP / reSOT](https://github.com/FulGerNet/rePOP), at `7c2a995`: the game's hooks,
  the renderer and the first port.
- [xboxrecomp](https://github.com/sp00nznet/xboxrecomp), inside it: the translator and
  the model of the Xbox.
- [xemu](https://github.com/xemu-project/xemu): the model of the sound chip.
- [SDL](https://github.com/libsdl-org/SDL), glslang, SPIRV-Tools, DirectXShaderCompiler.
- [Arch R](https://github.com/archr-linux/Arch-R) and
  [PortMaster](https://portmaster.games), the system and the way in.

Licences and the origin of every part: [PROVENANCE.md](../PROVENANCE.md).
