# Jade games for PortMaster, recompiled from your own discs

[![X](https://img.shields.io/badge/@maksim__nartov-1b1814?style=flat&logo=x&logoColor=f0d49c)](https://x.com/maksim_nartov)

Jade is the engine Ubisoft made for *Beyond Good & Evil* and then used for the
*Prince of Persia* trilogy. This repository turns Xbox games of that engine into
native programs for small ARM handhelds. There is no emulator inside: the game's
own code is translated from x86 to C on your computer, compiled for the console,
and drawn by its GPU through Vulkan.

**You need the original disc.** There is no game here, no built copy of one, and
nothing of the engine. The repository has the recipe: scripts that turn the image
of your own Xbox disc into a port, and all we wrote to make it run well on four
small cores and 1 GB of memory. Without the disc there is nothing to start.

| Game | Folder | State |
|---|---|---|
| Prince of Persia: The Sands of Time (2003) | [sands-of-time](sands-of-time/) | **0.8**: build it and play. 640×480, 30 to 59 frames a second depending on the room |

Every game has a folder of its own with its own scripts, page and version. Others
may follow; none is here yet, and there is no date.

*По-русски: [README.ru.md](README.ru.md)*

## Will it work for you?

| | Works | Does not |
|---|---|---|
| **Disc** | The American Xbox release (NTSC-U) of *The Sands of Time*, as an image of the whole disc | Other regions, other platforms, images with parts cut out. The scripts check and stop |
| **Computer** | Windows 10 and 11: an archive with everything in it. Linux on an x86-64 processor: Ubuntu 26.04 directly, any other in a container (Docker) | macOS; computers with an ARM processor |
| **Console** | R36S (RK3326, 1 GB) with **ArcherOS 3.3.1** (Arch R until 3.2.0, which works too) or **ROCKNIX** from December 2026, which is a little slower | ArkOS and dArkOS: they have no Vulkan for this chip or no Wayland desktop. [System by system](sands-of-time/README.md#the-console) |

The [page of the game](sands-of-time/README.md#what-you-need) has the details and the
reasons.

## From your disc to the console

```mermaid
flowchart LR
    disc["Image of your Xbox disc"] --> build
    here["This repository:<br>scripts and our own code"] --> build
    net["rePOP, SDL, compilers<br>(downloaded, checked by hash)"] --> build
    build["One command<br>on your PC"] --> ports["dist/ports"]
    ports -->|card reader or network| console["Ports menu of the console"]
```

**On Windows** download the archive for Windows from the *Releases* of this repository,
unpack it, put your disc image beside `build.bat` and start it. **On Linux:**

```sh
git clone <this repository>
cd jade-portmaster-recompile/sands-of-time
./build-docker.sh "/path/to/your disc.iso"     # any Linux with Docker
./build.sh "/path/to/your disc.iso"            # or this one, on Ubuntu 26.04
```

Then copy what is in `dist/ports` into `roms/ports` on the card. On Windows it takes
some ten minutes, and the folder opens by itself. The
[page of the game](sands-of-time/README.md) says what you need, how to install
over the network, and what to expect. [CHANGELOG.md](CHANGELOG.md) says what is
new.

What you build contains the game. Keep it on your own console: it is not yours
to pass on, and not ours.

## A small heat sink is worth more than any setting

The console all numbers here come from has one: a very small one on a piece of thermal
pad. It does not even cover the whole processor. It takes up the heat of the short peaks. Without it the R36S reaches 85 °C half a minute into the game and slows
its processor from 1416 to 600 MHz. With it the processor never went below 1008 MHz
in the same test, and the same room ran 12 to 27 % faster. [More about it](sands-of-time/README.md#the-heat-sink).

## What you may do with this

Almost everything here is under the [MIT licence](LICENSE): use it, change it,
build on it, keep the notice. The edits of the sound chip's model come from
[xemu](https://github.com/xemu-project/xemu) and are under the LGPL, the changes
to SDL under the zlib licence. [PROVENANCE.md](PROVENANCE.md) lists whose each
part is, what a build downloads, and what was left out on purpose.

## Thanks

This port stands on the work of others. [rePOP](https://github.com/FulGerNet/rePOP)
by the reSOT contributors brought *The Sands of Time* to other systems and is
where this port began. It is itself built with
[xboxrecomp](https://github.com/sp00nznet/xboxrecomp) by sp00nz, which turns an
Xbox program into code for today's processors. Thank you for doing it, and for
doing it in the open.

## If you change something

Turn the check on once in your clone:

```sh
git config core.hooksPath hooks
```

From then on `check.py` runs before every commit. It stops anything that must
not be here: files of the game, its texts, lines of its translated code,
pictures, home addresses and keys. Bug reports are welcome; please leave saved
games and the built program out of them.

*Prince of Persia*, *The Sands of Time* and *Beyond Good & Evil* are trademarks of
Ubisoft Entertainment, and Jade is the name of its engine. They only say here which
games this is for. This is a fan project with no connection to Ubisoft, Microsoft
or the PortMaster team.
