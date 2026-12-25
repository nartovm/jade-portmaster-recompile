#!/bin/bash
# The built game as a PortMaster port, in dist/:
#   dist/ports/           what goes into roms/ports on the card, complete
#   dist/sandsoftime.zip  the same without the files of the disc, for PortMaster
# Both hold the translated code of the game. They are for the console of whoever
# built them, and for nobody else.
set -euo pipefail
cd "$(dirname "$0")/.."
name=sandsoftime
port=dist/ports/$name
rm -rf dist
mkdir -p "$port/libs.aarch64" "$port/licenses" "$port/gamedata"
llvm-strip-21 -o "$port/sands.aarch64" local/game-build/sands
cp -L local/deps/sdl-build/libSDL3.so.0 "$port/libs.aarch64/"
chmod 755 "$port/sands.aarch64" "$port/libs.aarch64/libSDL3.so.0"
cp portmaster/launcher.sh "dist/ports/Prince of Persia The Sands of Time.sh"
chmod 755 dist/ports/*.sh
cp portmaster/{port.json,gameinfo.xml,resot-options.ini} "$port/"
cp portmaster/README.md "$port/$name.md"
cp VERSION "$port/"

deps=local/deps/upstream/build/deps
cp ../LICENSE "$port/licenses/LICENSE.txt"
cp ../LICENSES/LicenseRef-DejaVu.txt "$port/licenses/LICENSE-DejaVu.txt"
cp local/deps/upstream/LICENSE "$port/licenses/LICENSE-rePOP.txt"
cp local/deps/upstream/port/third_party/xboxrecomp/LICENSE "$port/licenses/LICENSE-xboxrecomp.txt"
cp local/deps/upstream/port/third_party/xboxrecomp/NOTICE "$port/licenses/NOTICE-xboxrecomp.txt"
cp local/deps/upstream/port/third_party/xboxrecomp/LICENSES/LGPL-2.1.txt "$port/licenses/LICENSE-xemu-LGPL-2.1.txt"
cp local/deps/SDL3-3.4.18/LICENSE.txt "$port/licenses/LICENSE-SDL3.txt"
cp "$deps/glslang/LICENSE.txt" "$port/licenses/LICENSE-glslang.txt"
cp "$deps/spirv-tools/LICENSE" "$port/licenses/LICENSE-SPIRV-Tools.txt"
cp "$deps/spirv-headers/LICENSE" "$port/licenses/LICENSE-SPIRV-Headers.txt"

# What the programs ask of the console's C library is what port.json has to say.
needs=$(for f in "$port/sands.aarch64" "$port/libs.aarch64/libSDL3.so.0"; do readelf -VW "$f"; done | grep -o 'GLIBC_2\.[0-9]*' | sort -Vu | tail -1)
grep -q "\"min_glibc\": \"${needs#GLIBC_}\"" "$port/port.json" || { echo "port.json: min_glibc has to be ${needs#GLIBC_}" >&2; exit 1; }

python3 -I - dist "$name.zip" <<'PYTHON'
import pathlib, sys, zipfile
root = pathlib.Path(sys.argv[1])
with zipfile.ZipFile(root / sys.argv[2], 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as out:
    for file in sorted((root / 'ports').rglob('*')):
        name = str(file.relative_to(root / 'ports'))
        info = zipfile.ZipInfo(name + '/' * file.is_dir(), (2003, 11, 6, 0, 0, 0))
        info.external_attr = (0o755 if file.is_dir() or file.stat().st_mode & 0o100 else 0o644) << 16
        info.compress_type = zipfile.ZIP_DEFLATED
        out.writestr(info, b'' if file.is_dir() else file.read_bytes())
PYTHON

# The disc's files are linked where that works: they take no space a second time.
files=(local/xbox-retail/{default.xbe,prince.bf,shaders.bin,MEDIA,SOUND,VIDEO})
cp -rl "${files[@]}" "$port/gamedata/" 2>/dev/null || cp -r "${files[@]}" "$port/gamedata/"
du -shL dist/ports dist/$name.zip
echo "Copy what is in dist/ports into roms/ports on the card,
or, with the console in the network: bash toolchain/install.sh ADDRESS"
