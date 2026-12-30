# Prince of Persia: The Sands of Time on the R36S

**Version 0.8**

The Xbox game of 2003 as a PortMaster port, built by you from your own disc. It
runs at the Xbox's own 640×480 with full glow and shadows, in English and the
other languages of the disc.

| On the console | Frames a second |
|---|---|
| Title screen, main menu | 59 |
| A small room | 58 |
| Three larger rooms, one of them with a fight | 42 to 45 |
| The heaviest rooms: the reservoir, a fight in the library | 28 to 38 |
| After an hour of play, the console at 80 °C and more | about a fifth lower |

The Xbox game counts time in steps of 1/30 s. Here every step is as long as the
frame really took, so the game runs at the right speed at any frame rate. The
numbers come from a console with [a small heat sink](#the-heat-sink) on its chip;
without one expect less.

*По-русски: [README.ru.md](README.ru.md)*

## What you need

### The disc

The image of **your own disc**, the American Xbox release (NTSC-U): one `.iso` of
7 825 162 240 bytes, or a `.zip` with it. It has to be the whole disc: smaller
images that some tools make, with the empty parts cut out, are refused. So are
the European and Japanese releases and the versions for other systems, because
the changes are made for this one executable. The scripts check it and stop
before they write anything. How to read a disc into an image depends on your
drive; this project does not help with that.

### The computer that builds

| System | |
|---|---|
| Windows 10 and 11, 64 bits | [an archive with everything in it](#on-windows): put your disc image beside `build.bat` and start it. 4 GB of memory, 5 GB of disk space |
| Ubuntu 26.04, x86-64 | `build.sh`, or in a container. 16 GB of disk space, a 2 GB download |
| Any other Linux, x86-64 | in a container, with `build-docker.sh`. Tried with Docker; Podman should do |
| macOS | no |
| Any computer with an ARM processor | no: the shader compiler the build downloads is made for x86-64 only |

On Linux the build uses as many cores as there are 1.5 GB pieces of memory.

### The console

The port needs four things from the system of the console. Popular systems for the
R36S have some of them; ArcherOS and ROCKNIX have all four.

| What it needs | Why |
|---|---|
| **Vulkan** from Arm's own driver for the Mali-G31, version g29p1 | the whole picture is made with it. OpenGL ES is on every system, but the port does not use it |
| **A Wayland desktop** | the port gives its pictures to one. Systems without a desktop let a program draw on the screen directly (KMS/DRM); this version of the port cannot |
| **PulseAudio**, or PipeWire in its place | the sound goes there. Plain ALSA is not enough yet |
| **glibc 2.38** or newer | the C library the port is linked against |

And PortMaster, two sticks, a 640×480 screen and 1 GB of memory.

| System | Vulkan | Wayland | Sound | glibc | |
|---|---|---|---|---|---|
| [ArcherOS 3.3.1](https://github.com/archr-linux/Arch-R/releases/tag/v3.3.1), called Arch R up to 3.2.0, for original consoles, GPU driver *libmali* | yes | yes | yes | yes | **works**: the port was made on 3.2.0 and tried with all updates of 30 December 2026 |
| [ROCKNIX](https://github.com/ROCKNIX/distribution) from 2 December 2026, GPU driver *libmali* | yes, the same g29p1 | yes | yes | yes | **works**, a little slower than Arch R but smooth. Its driver counts the way of the sticks in other units; the port turns them into those of Arch R |
| [dArkOS4Clone](https://github.com/lcdyk0517/arkos4clone) from November 2026, kernel 5.10 | yes, the same g29p1 | no | ALSA | yes | not yet: the port has to learn KMS/DRM and ALSA first |
| [dArkOS](https://github.com/christianhaitian/dArkOS) and its versions for the R36S, kernel 4.4 | not on this chip | no | ALSA | yes | no: as above, and there is no Vulkan. A system with kernel 5.10 can bring it |
| [ArkOS for the R36S](https://github.com/AeolusUX/ArkOS-R3XS) | no | no | ALSA | 2.30 | no: all four are missing |
| [AmberELEC](https://github.com/AmberELEC/AmberELEC) | no | no | not looked at | yes | no |

Only the first two lines were tried on a console. The others come from the sources and
release notes of those systems, read on 25 December 2026, and they change quickly.
If you try one, please say in an issue how it went.

- **What is ours to do:** drawing without a desktop and sound through ALSA. SDL can do
  both; the changes this port makes to SDL for its speed were only written for
  Wayland and have to follow.
- **What only the system can do:** Vulkan. Arm's driver comes as a finished file that
  has to match the driver in the kernel, so a port cannot bring its own.
- *Panfrost*, the free driver, is a different one with an experimental Vulkan. Arch R lets
  you choose it in *Settings → System → GPU driver*; not tried, stay with *libmali*.
- Clones of the R36S and other consoles have not been tried either. The build takes
  its system libraries for the RK3326 with Arch R.

## Build it

### On Windows

1. Download `sands-of-time-0.8-windows.zip` from the *Releases* of this repository
   and unpack all of it into a folder of its own.
2. Put your disc image into that folder and start `build.bat`, or drag the image onto
   `build.bat`.
3. After some ten minutes a folder opens. What is in it goes into `roms/ports` on the card.

The archive has everything the build needs, 84 MB: the parts of the port that have
nothing to do with the disc, already built, a compiler and Python. Nothing is
installed, nothing is downloaded, and nothing leaves your computer. **The game is not
in it**: its code is translated and compiled on your computer, from your disc. If the
build stops, start it again: it goes on from where it was.

Windows may warn about a program from the internet, as nobody has signed it: *More
info*, *Run anyway*. You can make the same archive yourself on Linux, with
`toolchain/make-kit.py` after a build.

### On Linux

With Docker or Podman:

```sh
./build-docker.sh "/path/to/your disc.iso"
```

Or on Ubuntu 26.04 without a container:

```sh
sudo apt-get install clang-21 lld llvm-21-dev pkgconf e2fsprogs curl unzip \
    xz-utils patch git rsync python3-pip
./build.sh "/path/to/your disc.iso"
```

It takes about five minutes on 14 cores, plus the downloads. The largest is Arch R's
image, 1.6 GB: the game is linked against the libraries of the system it will run
on. If you already have that image, name it as the second argument.

The build goes through eight steps and says which one it is at. If one fails, run
it again: finished steps are not repeated. Everything stays in this folder; nothing
is installed on the computer.

**Is it the same program?** From the same disc everybody gets the same program, to the
byte, on Windows and in the container on Linux. The build prints the SHA-256 sums
of the two files in `dist/ports/sandsoftime`. For version 0.8 they are:

```
sands.aarch64   38e7259c89fe052da6f0e61238a50e61fe9730c20f8f77747ad560ed7d9f5044
libSDL3.so.0    d4b8ce9ec2fb7f935445ed0eec8ab301ea2b93b8cd16aeadef6fe3e26f11cc83
```

On Ubuntu 26.04 without a container they are the same as long as its Clang is 21.1.8.
With another version of the compiler they will differ, and the port can still be right.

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
| L3 + R3 | show or hide the frame counter |
| A + X | leave a film or a scene, also one you have not seen yet |
| Select + Start for a second | leave the game |

- The buttons do what their labels say. *Port Settings → Controls* in the main
  menu assigns every action anew.
- *Port Settings → Graphics* has the frame limit, resolution, glow, shadows,
  texture size and filter, and the size of the text, 100 to 140 %. Left and
  Right change a line.
- The first start prepares about 1200 shaders before the title: under two minutes,
  with a counter on the screen. Let it finish; skipping it with B means stops in play.
  Every later start has them ready in a second or two, until the console gets new
  firmware. A rare shader that is not in the list is still compiled when it is needed.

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
than needed, and the last one is drawn straight onto the screen. What stands
behind a wall, lies off the screen or shows only its back is left out before the game
spends time on it. Unchanged geometry is noticed by watching the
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

**Films.** The port has a player of its own for them. The console's libavcodec (FFmpeg 6
on Arch R, 9 on ROCKNIX) decodes them on a thread of their own instead of the translated
decoder of 2003, at their full 30 frames a second.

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
6. `toolchain/package.py` makes the PortMaster port.

`toolchain/make-kit.py` packs the archive for Windows out of such a build. Steps 1, 3
and 4 and the compiling of the translated game then happen on Windows
(`windows/build.py`), the rest comes ready. Before the archive is written,
`toolchain/check-kit.py` compares every file in it with the whole disc.

| Folder | |
|---|---|
| `src/` | the port: runtime, graphics, sound, compiler passes, and a test next to each part |
| `toolchain/` | scripts that download, build, test, install and make the archive for Windows |
| `windows/` | what runs on Windows |
| `tools/` | the disc importer |
| `portmaster/` | the launcher and what PortMaster wants to know |
| `local/`, `dist/` | what a build makes; both contain the game and stay out of git |

`bash toolchain/test.sh` runs the tests. Some of them use the translated game, so
build it first.

## The heat sink

The numbers on this page come from a console with a very small heat sink. It sits on a
piece of thermal pad and does not even cover the whole processor. That is enough: it adds
mass that takes up the heat, so short peaks no longer push the chip to its limit. It was put on in the middle of the work, so there are numbers from
the same room before and after:

| The same room, the same settings | Bare chip | With the heat sink |
|---|---|---|
| From 60 to 80 °C | 20 s | 69 s |
| 85 °C, where the system slows the chip hard | after 30 s | not reached in 95 s |
| The slowest the processor got | 600 MHz after 50 s | 1008 MHz |
| Frames a second, light settings | 24 to 25 | 27 to 32 |
| The longest pause when the camera turns | 0.49 s | 0.25 s |

So 12 to 27 % more frames, for a part that costs next to nothing. No setting gives
as much. It also means that a console without one will be slower than the table at
the top, most of all after the first minute.

Opening the console and putting something onto its chip is at your own risk. Keep the
metal away from the parts around the chip, and make sure the case still closes
without pressing on it.

## Limits

- It is not a steady 60 frames a second. Even with the heat sink the console gets to
  82 °C and more after a while and slows its processor from 1416 to about 1000 MHz.
- All 30 maps of the game's own level list load and run. The whole story has not
  been played through on the console yet.
- A room you enter for the first time can stop the picture for a moment, until its
  shaders are compiled.
- One disc, one console, one system: see [What you need](#what-you-need).
- With the screen off the game stands still, and goes on when you turn it on again.
- This is version 0.8, not 1.0. If something breaks, `log.txt` and `conf/logs` in
  `ports/sandsoftime` say what; please leave saved games and the built program out of
  a report.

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
