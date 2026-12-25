#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export POP_SYSROOT=$PWD/local/deps/host
export PATH="$POP_SYSROOT/usr/bin:$PATH"
export LD_LIBRARY_PATH="$POP_SYSROOT/usr/lib/x86_64-linux-gnu"
for lib in libstdc++.so.6.0.33 libgcc_s.so.1; do
    if [[ ! -s $POP_SYSROOT/target-lib/$lib ]]; then
        debugfs -R "dump /usr/lib/$lib $POP_SYSROOT/target-lib/$lib" local/root.ext4
    fi
    test -s "$POP_SYSROOT/target-lib/$lib"
    link="$POP_SYSROOT/target-lib/${lib%%.so.*}.so"
    if [[ ! $link -ef $POP_SYSROOT/target-lib/$lib ]]; then
        ln -sfn "$lib" "$link"
    fi
done
build=${SANDS_BUILD:-local/game-build}
cmake -G Ninja -B "$build" -S src --toolchain "$PWD/toolchain/arm64.cmake" \
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -L$POP_SYSROOT/target-lib -Wl,--gc-sections -Wl,--build-id=none" \
    "-DCMAKE_CXX_FLAGS_RELEASE=-O2 -mno-outline-atomics -ffunction-sections -fdata-sections -DNDEBUG" \
    -DSPIRV_WERROR=OFF -DPython3_EXECUTABLE=/usr/bin/python3 \
    "-DSANDS_STAGE=${SANDS_STAGE:-linux-src}" "-DSANDS_PGO=${SANDS_PGO:-}" "-DSANDS_PGO_DATA=${SANDS_PGO_DATA:-}"
cmake --build "$build" --parallel "${JOBS:-10}" --target "${@:-sands}"
