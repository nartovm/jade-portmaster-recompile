# Prince of Persia for PortMaster, recompiled from your own disc

Three Xbox games about the Prince as native programs for small ARM handhelds.
There is no emulator inside: the game's own code is translated from x86 to C on
your computer, compiled for the console, and drawn by its GPU through Vulkan.

**There is no game here, and no built copy of one.** This repository has the
recipe: scripts that turn the image of your own Xbox disc into a port, and all
we wrote to make it run well on four small cores and 1 GB of memory.

| Game | Folder | State |
|---|---|---|
| The Sands of Time, 2003 | [sands-of-time](sands-of-time/) | plays on the R36S at 640×480, 27 to 53 frames a second |
| Warrior Within, 2004 | [warrior-within](warrior-within/) | planned, nothing there yet |
| The Two Thrones, 2005 | [the-two-thrones](the-two-thrones/) | planned, nothing there yet |

*По-русски: [README.ru.md](README.ru.md)*

## From your disc to the console

```mermaid
flowchart LR
    disc["Image of your Xbox disc"] --> build
    here["This repository:<br>scripts and our own code"] --> build
    net["rePOP, SDL, compilers<br>(downloaded, checked by hash)"] --> build
    build["build.sh on your Linux PC,<br>one command"] --> ports["dist/ports"]
    ports -->|card reader or network| console["Ports menu of the console"]
```

```sh
git clone <this repository>
cd prince-of-persia-portmaster-recompile/sands-of-time
./build.sh "/path/to/your disc.iso"
```

Then copy what is in `dist/ports` into `roms/ports` on the card. The
[page of the game](sands-of-time/README.md) says what you need, how to install
over the network, and what to expect.

What you build contains the game. Keep it on your own console: it is not yours
to pass on, and not ours.

## What you may do with this

Almost everything here is under the [MIT licence](LICENSE): use it, change it,
build on it, keep the notice. The edits of the sound chip's model come from
[xemu](https://github.com/xemu-project/xemu) and are under the LGPL, the changes
to SDL under the zlib licence. [PROVENANCE.md](PROVENANCE.md) lists whose each
part is, what a build downloads, and what was left out on purpose.

## If you change something

Turn the check on once in your clone:

```sh
git config core.hooksPath hooks
```

From then on `check.py` runs before every commit. It stops anything that must
not be here: files of the game, its texts, lines of its translated code,
pictures, home addresses and keys. Bug reports are welcome; please leave saved
games and the built program out of them.

*Prince of Persia* and the names of the three games are trademarks of Ubisoft
Entertainment. This is a fan project with no connection to Ubisoft, Microsoft or
the PortMaster team.
