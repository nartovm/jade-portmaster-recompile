#!/bin/bash
# Host-side checks need neither a connected handheld nor a game dump.
set -euo pipefail
cd "$(dirname "$0")/.."
for src in toolchain/*.sh portmaster/*.sh; do bash -n "$src"; done
python3 -B tools/test_import_disc.py
mkdir -p local
python3 -B src/test_localize.py
python3 -B src/test_localize_fp.py
python3 -B src/test_splitflags.py
python3 -B src/test_extended.py
python3 -B src/test_shared_counts.py
python3 -B src/test_warm_seed.py
python3 -B src/test_recipe.py
python3 -B src/test_bindings.py
python3 -B src/test_vsh_table.py
for test in test_vblank test_upload test_counter test_resident test_ring_tags test_roomtex test_passes test_pso_policy test_nowait test_overlay test_prewarm \
            test_pb_ring test_pb_lost test_spike_diag test_stall test_freeze test_gfx_settings test_graphicsmenu test_hwvideo test_fence test_uniforms test_shaders_bin \
            test_discard test_glow_dce test_level_queue test_audio_gain test_vsh_cache test_loadhold test_writetrack test_slots test_records test_border test_compact test_audio_thread test_prepare test_game_step test_panel test_late_pass test_hidden test_jit_zone test_ui_sheet test_menu_text test_screen_copy test_pb_join test_pb_state test_faint test_cull test_elems test_pace test_depth_offset test_timer_wait test_mesh test_lists test_moving test_queued; do
    clang-21 -std=c11 -O2 -Wall -Wextra -Werror "src/$test.c" -pthread -lm -ldl -o "local/$test"
    "local/$test"
    echo "$test OK"
done
python3 -B src/test_apu.py

# Differential tests also exercise the game-specific hooks when a lift has been staged.
stage=local/${SANDS_STAGE:-linux-src}
src=$stage/port/third_party/xboxrecomp/src
if [[ -f local/lift/gen/recomp_types.h && -f $stage/d3d8_0000.c ]]; then
    python3 -B src/test_geometry.py
    python3 -B src/test_expand.py
    python3 -B src/test_icalls.py
    python3 -B src/test_guest_addr.py
    python3 -B src/test_sse.py
    python3 -B src/test_code_ahead.py
    python3 -B src/test_pb_staged.py
    clang-21 -std=gnu11 -O1 -fwrapv -fno-strict-aliasing -ffunction-sections -fdata-sections -Wno-parentheses-equality \
        -DSANDS_STAGED -DRESOT_LINUX=1 -DRESOT_RUNTIME_RETAIL=1 -Isrc -I"$stage" -I"$stage/gen" -I"$src/kernel" \
        src/test_pb_lost.c "$stage/d3d8_0000.c" -Wl,--gc-sections -lm -ldl -o local/test_pb_lost_staged
    report=$(SANDS_TEST_LOSE=2 local/test_pb_lost_staged 2>&1) || { echo "$report"; exit 1; }
    [[ $(grep -c '^\[PB\] stream lost' <<<"$report") == 4 ]] || { echo "$report"; exit 1; }
    echo "test_pb_lost_staged OK"
    python3 -B src/test_frame_staged.py
    python3 -B src/test_d3d.py
    python3 -B src/test_wave.py
    python3 -B src/test_grains.py
    python3 -B src/test_walk.py
    python3 -B src/test_scene.py
    python3 -B src/test_vsh_place.py
    python3 -B src/test_lights.py
    python3 -B src/test_water.py
fi

if [[ -f $src/kernel/uniforms.h ]]; then
    python3 -B src/test_hotpaths.py
    clang-21 -O2 -I"$src/kernel" "$src/kernel/nv2a_vsh_interp.c" \
        local/deps/upstream/port/third_party/xboxrecomp/tests/nv2a_vsh/nv2a_vsh_test.c \
        -lm -o local/test_vsh_interp
    local/test_vsh_interp
    clang-21 -std=c11 -O2 -Wall -Wextra -Werror -I"$src/d3d" src/test_roompack.c -pthread -o local/test_roompack
    local/test_roompack
    echo "test_roompack OK"
    for test in test_geometry_digest test_uniforms test_texture16 test_tex_neon test_vfetch_neon; do
        clang-21 -std=gnu11 -O2 -Wall -Wextra -Werror -I"$src/d3d" -I"$src/kernel" -DSANDS_STAGED \
            "src/$test.c" -lm -o "local/$test"
        "local/$test"
    done
fi
shaders=${SANDS_BUILD:-local/game-build}/native-shaders
if [[ -f $shaders/ps_simple.spirv ]]; then
    python3 -B src/test_ps_prefix.py "$shaders"
fi
# The offscreen Vulkan checks require the patched host library and a Vulkan ICD.
if [[ -f local/host-sdl/libSDL3.so && -f $shaders/nv2a_native_shaders.h ]]; then
    for test in test_gpu_lifetime test_gpu_texture16 test_gpu_pool test_gpu_reuse test_pipeline_cache test_gpu_timing test_gpu_present \
                test_followup; do
        clang-21 -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-function \
            -Ilocal/deps/SDL3-3.4.18/include -Ilocal/deps/SDL3-3.4.18/src/video/khronos -I"$shaders" "src/$test.c" \
            -Llocal/host-sdl -Wl,-rpath,"$PWD/local/host-sdl" -lSDL3 -o "local/$test"
        # Presenting to a headless surface needs a driver that allows it: lavapipe.
        lvp=/usr/share/vulkan/icd.d/lvp_icd.json
        if [[ $test == test_gpu_present && -f $lvp ]]; then
            SDL_VIDEODRIVER=offscreen VK_DRIVER_FILES=$lvp "local/$test"
        else
            SDL_VIDEODRIVER=offscreen "local/$test"
        fi
    done
    if [[ -x local/deps/dxc/bin/dxc ]]; then
        python3 -B src/test_gpu_binds.py
    fi
fi
if [[ -f local/host-vsh-build/compiler/glslang/glslang/libglslang.a && -f local/host-sdl/libSDL3.so && -f $shaders/vs_uber.spirv ]]; then
    python3 -B src/test_projection.py "$shaders"
    python3 -B src/test_fast_ps.py "$shaders"
    python3 -B src/test_prune.py "$shaders"
fi
