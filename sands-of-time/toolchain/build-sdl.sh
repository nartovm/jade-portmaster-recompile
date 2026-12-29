#!/bin/bash
# SDL 3.4.18 with the changes of this port. rePOP's own additions to it come
# from fetch-game.sh, which has to run before this.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
cd local/deps
echo '9cd42377704398796071b8597cd7e21da254a43bad98c4199739647adc13fa6f  SDL3-3.4.18.zip' | sha256sum -c -
vk=SDL3-3.4.18/src/gpu/vulkan/SDL_gpu_vulkan.c
present_patch=$root/toolchain/sdl-present.patch
trim_patch=$root/toolchain/sdl-trim-buffers.patch
lifetime_patch=$root/toolchain/sdl-lifetime.patch
pool_patch=$root/toolchain/sdl-image-pool.patch
upload_patch=$root/toolchain/sdl-upload.patch
border_patch=$root/toolchain/sdl-border.patch
ahead_patch=$root/toolchain/sdl-vertex-ahead.patch
map_patch=$root/toolchain/sdl-map-buffer.patch
defrag_patch=$root/toolchain/sdl-defrag.patch
cache=$root/toolchain/sdl-pipeline-cache
stamp=$(sha256sum "$present_patch" "$trim_patch" "$lifetime_patch" "$pool_patch" "$upload_patch" "$border_patch" "$ahead_patch" "$map_patch" "$defrag_patch" "$cache."{patch,inc} "$root/toolchain/gpu-trace."{py,inc} | sha256sum)
if [[ ! -f SDL3-3.4.18/.patched || $(cat SDL3-3.4.18/.patched) != "$stamp" ]]; then
    unzip -qo SDL3-3.4.18.zip
    python3 -I upstream/tools/patch-sdl-gpu-query.py SDL3-3.4.18
    patch --batch --fuzz=0 "$vk" < "$present_patch"
    patch --batch --fuzz=0 "$vk" < "$trim_patch"
    patch --batch --fuzz=0 "$vk" < "$lifetime_patch"
    patch --batch --fuzz=0 "$vk" < "$pool_patch"
    patch --batch --fuzz=0 "$vk" < "$upload_patch"
    patch --batch --fuzz=0 "$vk" < "$border_patch"
    patch --batch --fuzz=0 "$vk" < "$ahead_patch"
    patch --batch --fuzz=0 "$vk" < "$map_patch"
    patch --batch --fuzz=0 "$vk" < "$defrag_patch"
    patch --batch --fuzz=0 "$vk" < "$cache.patch"
    grep -q '^#include ".*resot_pipeline_cache_vulkan.inc"' "$vk"
    sed -i '/^#include ".*resot_pipeline_cache_vulkan.inc"/c\#include "sdl-pipeline-cache.inc"' "$vk"
    cp "$cache.inc" "$(dirname "$vk")/"
    # GPU pass timestamps (off unless SANDS_GPU_PASS_TIME is set) and wait accounting.
    python3 -I "$root/toolchain/gpu-trace.py" "$vk"
    sed -i 's/^    RESOT_GetVulkanQueryAPI;$/&\n    RESOT_SamplerBorders;\n    RESOT_MapVulkanBuffer;/' SDL3-3.4.18/src/dynapi/SDL_dynapi.sym
    printf '%s\n' "$stamp" > SDL3-3.4.18/.patched
fi
# On the 1 GiB shared-memory RK3326, Vulkan's 64 MiB rounding
# consumes most remaining headroom during a scene change.
sed -i -E '/^#define SMALL_ALLOCATION_SIZE /c\#define SMALL_ALLOCATION_SIZE 4194304 // 4 MiB' "$vk"
sed -i -E '/^#define LARGE_ALLOCATION_INCREMENT /c\#define LARGE_ALLOCATION_INCREMENT 8388608 // 8 MiB' "$vk"
export POP_SYSROOT=$PWD/host
export PATH="$POP_SYSROOT/usr/bin:$PATH"
export LD_LIBRARY_PATH="$POP_SYSROOT/usr/lib/x86_64-linux-gnu"
export PKG_CONFIG_LIBDIR="$POP_SYSROOT/usr/lib/pkgconfig"
export PKG_CONFIG_SYSROOT_DIR="$POP_SYSROOT"
mkdir -p "$PKG_CONFIG_LIBDIR"
# Link against Arch R's glibc. Ubuntu's libm requests newer symbol versions.
mkdir -p host/target-lib
for lib in libc.so.6 libm.so.6 ld-linux-aarch64.so.1; do
    if [[ ! -s host/target-lib/$lib ]]; then
        debugfs -R "dump /usr/lib/$lib host/target-lib/$lib" ../root.ext4
    fi
    test -s "host/target-lib/$lib"
done
ln -sfn libm.so.6 host/target-lib/libm.so
echo 'GROUP ( /target-lib/libc.so.6 /usr/aarch64-linux-gnu/lib/libc_nonshared.a AS_NEEDED ( /target-lib/ld-linux-aarch64.so.1 ) )' >host/target-lib/libc.so
for pc in "$LD_LIBRARY_PATH"/pkgconfig/{wayland-*,egl,xkbcommon,libpulse}.pc; do
    sed -e 's@/lib/x86_64-linux-gnu@/lib@g' -e '/^Requires.private: libffi/d' "$pc" > "$PKG_CONFIG_LIBDIR/${pc##*/}"
done
for lib in libpulse.so.0.24.3 libwayland-client.so.0.25.0 libwayland-cursor.so.0.25.0 libwayland-egl.so.1.25.0 \
        libxkbcommon.so.0.0.0 libEGL.so.1.1.0 libGLESv2.so.2.1.0; do
    if [[ ! -s host/usr/lib/$lib ]]; then
        debugfs -R "dump /usr/lib/$lib host/usr/lib/$lib" ../root.ext4
    fi
    test -s "host/usr/lib/$lib"
    soname=$(readelf -d "host/usr/lib/$lib" | sed -n 's/.*(SONAME).*\[\(.*\)\]/\1/p')
    test -n "$soname"
    cp "host/usr/lib/$lib" "host/usr/lib/$soname"
    ln -sfn "$soname" "host/usr/lib/${lib%%.so.*}.so"
done
# The target exports XKB symbols through V_1.6.0. Host headers also declare
# xkb_keymap_mod_get_mask (1.10), which would break SDL's Wayland loader.
sed -i 's/^Version:.*/Version: 1.6.0/' "$PKG_CONFIG_LIBDIR/xkbcommon.pc"
cmake -G Ninja -B sdl-build -S SDL3-3.4.18 --toolchain "$root/toolchain/arm64.cmake" \
    "-DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=lld -L$POP_SYSROOT/target-lib" \
    -DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST_LIBRARY=OFF \
    -DSDL_TESTS=OFF -DSDL_X11=OFF -DSDL_KMSDRM=OFF -DSDL_WAYLAND=ON -DSDL_WAYLAND_LIBDECOR=OFF \
    -DSDL_VULKAN=ON -DSDL_OPENGL=OFF -DSDL_OPENGLES=ON -DSDL_HIDAPI=OFF \
    -DSDL_AUDIO=ON -DSDL_DUMMYAUDIO=ON -DSDL_DISKAUDIO=OFF -DSDL_ALSA=OFF -DSDL_OSS=OFF \
    -DSDL_PIPEWIRE=OFF -DSDL_PULSEAUDIO=ON -DSDL_PULSEAUDIO_SHARED=ON -DSDL_JACK=OFF -DSDL_SNDIO=OFF
config=sdl-build/include-config-release/build_config/SDL_build_config.h
grep -q '^#define SDL_AUDIO_DRIVER_PULSEAUDIO 1$' "$config"
grep -q '^#define SDL_AUDIO_DRIVER_PULSEAUDIO_DYNAMIC "libpulse.so.0"$' "$config"
grep -q '^#define SDL_AUDIO_DRIVER_DUMMY 1$' "$config"
grep -q '^#define SDL_VIDEO_DRIVER_WAYLAND 1' sdl-build/include-config-release/build_config/SDL_build_config.h
grep -q '^#define SDL_XKBCOMMON_VERSION_MINOR 6$' sdl-build/include-config-release/build_config/SDL_build_config.h
cmake --build sdl-build --parallel 8 --target SDL3-shared
readelf --dyn-syms -W sdl-build/libSDL3.so.0 | grep -E 'RESOT_|NEEDED'
