#!/bin/bash
# Dependencies stay in the local build tree. No sudo or system package changes.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p local/{sysroot,debs,deps/{host,build-debs}}
cd local
(
    cd debs
    apt-get download libsdl3-dev libc6-dev-arm64-cross linux-libc-dev-arm64-cross glslang-tools libvulkan-dev
    for pkg in *.deb; do dpkg-deb -x "$pkg" ../sysroot; done
)
cd deps
if [[ ! -s SDL3-3.4.18.zip ]]; then
    curl -fsSL --retry 3 -o SDL3-3.4.18.zip.part \
        https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.zip
    mv SDL3-3.4.18.zip.part SDL3-3.4.18.zip
fi
echo '9cd42377704398796071b8597cd7e21da254a43bad98c4199739647adc13fa6f  SDL3-3.4.18.zip' | sha256sum -c -
(
    cd build-debs
    apt-get download cmake cmake-data ninja-build libarchive13t64 libjsoncpp26 librhash1 libuv1t64 \
        libpulse-dev libwayland-bin libwayland-dev libxkbcommon-dev libdecor-0-dev libegl-dev \
        libgles-dev libgl-dev libglx-dev libgcc-15-dev-arm64-cross libc6-arm64-cross \
        libgcc-s1-arm64-cross libstdc++-15-dev-arm64-cross libstdc++6-arm64-cross
    for pkg in *.deb; do dpkg-deb -x "$pkg" ../host; done
)
for pkg in ../debs/{libc6-dev*,linux-libc*,libvulkan*}.deb; do dpkg-deb -x "$pkg" host; done
