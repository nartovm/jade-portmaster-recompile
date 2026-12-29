# What is here, whose it is, and what is not here

## Not here

- **Nothing of the game or its engine.** No executable, no picture, sound, film, text or
  font, no saved game, no key, and no word on where to find a copy.
- **Not its code in another form.** The translation of the game to C is made on
  your computer from your disc and stays in `local/`. So does the finished
  program, which contains it. Neither is ours to share, and neither is yours.
- **No picture of the game**, not even a screenshot.
- **Two files a build could use and does without.** The console works faster
  the first time with a list of ready vertex programs and pipelines. Both hold
  pieces of the game, so everyone's own console makes them.

`check.py` looks for all of this before every commit. After a build it also
compares every file with the translated game and with the texts in its
executable: four lines in a row that agree stop the commit.

## Here

| What | Whose | Licence |
|---|---|---|
| The port: runtime, graphics, sound, compiler passes, scripts, tests | written for this project | MIT |
| Edits that quote [rePOP](https://github.com/FulGerNet/rePOP) or [xboxrecomp](https://github.com/sp00nznet/xboxrecomp) to say where a change goes | reSOT contributors; sp00nz | MIT |
| Edits of the model of the Xbox's sound chip: `src/apu*`, `src/test_apu.*`, two places in `src/quiet.py` | the authors of [xemu](https://github.com/xemu-project/xemu): espes, Jannik Vogel, Matt Borgerson | LGPL 2.1 or later |
| Changes to [SDL](https://github.com/libsdl-org/SDL) 3.4.18: `toolchain/sdl-*`, `toolchain/gpu-trace.*` | Sam Lantinga and contributors, plus rePOP's additions | zlib and MIT |
| 27 letters of DejaVu Sans, drawn as small pictures for the "Preparing shaders" screen: `src/prepare_font.h` | Bitstream, Inc.; the DejaVu project | DejaVu |

`REUSE.toml` has the same for every single file, the texts of the licences are in
`LICENSES/`. SDL is altered here, and so is its library in a build.

### Routines written anew

About 150 of the game's 14 408 routines are repaired or replaced; a third of them
belong to the copy of Direct3D 8 that is linked into every Xbox game. The
repairs are edits like "after this line, add that one": a few words of the
translated text say where. The replacements are our own code. They keep the
addresses and the order of the data, as the rest of the game expects both, and
do the work in their own way, mostly with ARM's vector instructions.

### `sands.profdata.xz`

It tells the compiler how often each function ran on the console during a walk
through the game: names such as `sub_000CF790`, which are addresses, and
numbers. It was measured with Clang's own profiler and has no code in it.

## What a build downloads

| What | From | Licence |
|---|---|---|
| rePOP at `7c2a995`, with xboxrecomp | GitHub | MIT, parts LGPL 2.1 or later |
| SDL 3.4.18 | GitHub | zlib |
| glslang, SPIRV-Tools, SPIRV-Headers | GitHub, Khronos | BSD, Apache 2.0, MIT and others |
| DirectXShaderCompiler 1.9.2609 | GitHub, Microsoft | NCSA; used on the PC only |
| Capstone 5.0.6 | PyPI | BSD; used on the PC only |
| Libraries and headers for ARM64, and in a container the compiler | Ubuntu's archive; in a container as it was on 25 December 2026 | their own |
| The image of Arch R 3.2.0, for the libraries of the console | GitHub, Arch R | their own; nothing of it goes into the port |

rePOP's repository also has the game's code in translation, a picture of the
game's logo and letters drawn from a typeface whose terms nobody has checked.
`fetch-game.sh` names the files the build needs and leaves those on the server.
The game draws its logo and its letters from your disc. The console redraws both
at twice the size from the disc's own pictures (`src/ui_sheet.h`); the result
stays on the console, in the folder with your saves.

## In the archive for Windows

`sands-of-time-0.8-windows.zip` is not in this repository but in its *Releases*.
It holds what the repository holds, and besides:

| What | Whose | Licence |
|---|---|---|
| The parts of the port that do not depend on the disc, compiled: `engine/lib`, `engine/libSDL3.so.0` | this project, rePOP, xboxrecomp, xemu, SDL, Khronos: see above | the same as their sources, which the tables above name |
| The files of rePOP and xboxrecomp that the build reads, unchanged: `local/deps/upstream` | reSOT contributors; sp00nz; xemu for the sound chip and the names of the graphics chip's registers | MIT, LGPL 2.1 or later |
| Names of functions in the console's system libraries, without the functions: `engine/system` | facts about them, written for this project | MIT |
| Headers of the GNU C library 2.43 and of Linux 7.0, from Ubuntu: `engine/include/linux`. Text, no compiled code | their authors | LGPL 2.1 or later; GPL 2 with the system call note |
| LLVM 21.1.8 with Clang and LLD as MSYS2 builds them, and the small libraries it needs: `compiler/` | their authors | Apache 2.0 with the LLVM exception, zlib, BSD, MIT |
| Python 3.14.11, Capstone 5.0.6, libffi and liblzma, by MSYS2 too: `python/`, `local/deps/py` | Python Software Foundation; Nguyen Anh Quynh and others; Anthony Green and others; the Tukaani project | PSF, BSD, MIT, 0BSD |

`engine/licenses`, `compiler/licenses` and `python/licenses` have the texts;
`engine/licenses/SOURCES.txt` says where the sources are. All of it is free software
that anybody may pass on. Two things were changed to keep it so. The Python of
python.org comes with a library of Microsoft's that is not free, so this is another
build of the same Python. And the program starts with our own first instructions
(`src/start.S`) instead of the start-up files of the GNU C library and GCC.

**The game is not in it.** `toolchain/make-kit.py` takes files by name. Then
`toolchain/check-kit.py` compares every byte of the archive with the program on the
disc, 47 bytes in a row being enough to stop it, and with the disc's other files,
4 KB in a row. Eight pieces do agree, and all are what everybody has: the table of
CRC-32, the steps of a sound format, the names of the months. Each is listed there
with the reason. It also asks of every file whose it is and whether its licence is in
the archive.

## Names

*Prince of Persia*, *The Sands of Time* and *Beyond Good & Evil* are trademarks of
Ubisoft Entertainment, and Jade is the name of its engine. They are used here to say
which games the ports are for; nothing of the engine is in the repository. This
project has no connection with Ubisoft or with Microsoft.

If something here is yours and should not be, say so in an issue: it will go.
