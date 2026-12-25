#!/bin/bash
# From your own Xbox disc to the game for the R36S, in one command:
#   ./build.sh DISC.iso|DISC.zip [ArchR-R36S....img.gz]
# Without the second argument the system image is downloaded (1.6 GB): the game
# is linked against the libraries of the system it will run on.
# Everything stays in this folder, nothing is installed on this computer. After
# an error run it again: steps that are done are not repeated.
set -euo pipefail
cd "$(dirname "$0")"

image_url=https://github.com/archr-linux/Arch-R/releases/download/v3.2.0/ArchR-R36S.aarch64-20261207-original.img.gz
image_sha=1e2f467c9f07635bea8cc54c70a86e92c38d6b3b321003ac9f5cf0c7d5206e57
say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
die() { printf '%s\n' "$*" >&2; exit 1; }

say "1/8 Tools"
missing=()
for tool in clang-21 clang++-21 llvm-config-21 llvm-strip-21 ld.lld pkg-config debugfs curl unzip xz patch git rsync python3 apt-get dpkg-deb; do
    command -v "$tool" >/dev/null || missing+=("$tool")
done
[[ -d $(llvm-config-21 --includedir 2>/dev/null)/llvm ]] || missing+=("the headers of LLVM 21")
command -v uv >/dev/null || python3 -m pip --version >/dev/null 2>&1 || missing+=("pip")
(( ${#missing[@]} == 0 )) || die "Missing: ${missing[*]}
On Ubuntu 26.04:
  sudo apt-get install clang-21 lld llvm-21-dev pkgconf e2fsprogs curl unzip xz-utils patch git rsync python3-pip"
# A compiler takes up to 1.5 GB for the largest files.
memory=$(awk '/^MemTotal/ { print int($2 / 1572864) }' /proc/meminfo)
JOBS=${JOBS:-$(( $(nproc) < memory ? $(nproc) : memory > 0 ? memory : 1 ))}
export JOBS
echo "All there, $JOBS jobs at a time"
mkdir -p local

say "2/8 Disc"
if [[ -s local/xbox-retail/default.xbe ]]; then
    echo "Already imported"
else
    python3 tools/import_disc.py "${1:?name your disc image, an .iso or a .zip with one}"
fi

say "3/8 Libraries of the console's system"
if [[ -s local/root.ext4 ]]; then
    echo "Already there"
else
    image=${2:-local/ArchR.img.gz}
    if [[ ! -s $image ]]; then
        [[ -z ${2:-} ]] || die "No such file: $2"
        curl -fL --retry 3 -C - -o "$image.part" "$image_url"
        mv "$image.part" "$image"
    fi
    echo "$image_sha  $image" | sha256sum -c -
    # The root partition: 6 GiB from 272 MiB on. Holes stay holes.
    python3 -I - "$image" local/root.ext4 <<'PYTHON'
import gzip, os, sys
MB, start, count = 1 << 20, 272, 6144
part = sys.argv[2] + '.part'
with gzip.open(sys.argv[1]) as src, open(part, 'wb') as out:
    for _ in range(start):
        if len(src.read(MB)) != MB: sys.exit('Truncated image')
    for _ in range(count):
        data = src.read(MB)
        if len(data) != MB: sys.exit('Truncated image')
        if data.count(0) == MB: out.seek(MB, 1)
        else: out.write(data)
    out.truncate(count * MB)
os.rename(part, sys.argv[2])
PYTHON
fi

say "4/8 rePOP, the shader compiler"
bash toolchain/fetch-game.sh

say "5/8 Compiler libraries and SDL"
if [[ ! -e local/deps/.setup-done ]]; then
    bash toolchain/setup.sh
    touch local/deps/.setup-done
fi
bash toolchain/build-sdl.sh

say "6/8 Translating the game's code from x86 to C"
if [[ -e local/lift/.done ]]; then
    echo "Already translated"
else
    bash toolchain/lift.sh >local/lift.log 2>&1 || { tail -20 local/lift.log; die "The log is in local/lift.log"; }
    touch local/lift/.done
fi

say "7/8 Our changes to it"
python3 src/prepare.py

say "8/8 Compiling for the console"
# How often each function ran on the console: the compiler lays out the code by
# it, for some 6 % more frames. toolchain/pgo.sh measures a new one.
profile=$PWD/local/pgo/sands.profdata
mkdir -p local/pgo
xz -dc src/sands.profdata.xz >"$profile.part"
# A newer one than the last build had: everything is compiled again.
if cmp -s "$profile.part" "$profile"; then rm "$profile.part"
else mv "$profile.part" "$profile"; rm -rf local/game-build/CMakeFiles/{lifted,sands}.dir; fi
SANDS_PGO=use SANDS_PGO_DATA=$profile bash toolchain/game.sh >local/game.log 2>&1 || { grep -m5 -A4 error local/game.log || tail -20 local/game.log; die "The log is in local/game.log"; }

say "Done"
python3 toolchain/package.py
