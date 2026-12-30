#!/bin/bash
# Prince of Persia: The Sands of Time, built from the player's own Xbox disc.
# PortMaster knows the console: its folders, its pad and its messages.
XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}
for controlfolder in /opt/system/Tools/PortMaster /opt/tools/PortMaster "$XDG_DATA_HOME/PortMaster" /roms/ports/PortMaster; do
  [ -d "$controlfolder" ] && break
done
source "$controlfolder/control.txt"
[ -f "$controlfolder/mod_${CFW_NAME}.txt" ] && source "$controlfolder/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/sandsoftime"
cd "$GAMEDIR" || exit 1
mkdir -p conf
> log.txt && exec > >(tee log.txt) 2>&1
echo "The Sands of Time for PortMaster, version $(cat VERSION 2>/dev/null)"

stop() {
  echo "$1"
  pm_message "$1"
  sleep 10
  pm_finish
  exit 1
}

missing=
for file in default.xbe prince.bf shaders.bin MEDIA SOUND VIDEO; do
  [ -e "gamedata/$file" ] || missing="$missing $file"
done
[ -z "$missing" ] || stop "The files of your Xbox disc go into ports/sandsoftime/gamedata. Not there yet:$missing"

# What this port cannot do without, and not every system has.
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/run/0-runtime-dir} WAYLAND_DISPLAY=${WAYLAND_DISPLAY:-wayland-1}
if [ ! -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]; then
  desktop=
  for socket in "$XDG_RUNTIME_DIR"/wayland-[0-9] /run/*-runtime-dir/wayland-[0-9] /run/user/*/wayland-[0-9]; do
    [ -S "$socket" ] && desktop=$socket && break
  done
  [ -n "$desktop" ] || stop "This port needs a system with a Wayland desktop, such as Arch R 3.2.0. There is none here."
  export XDG_RUNTIME_DIR=${desktop%/*} WAYLAND_DISPLAY=${desktop##*/}
fi
vulkan=
for lib in /usr/lib /usr/lib64 /usr/lib/aarch64-linux-gnu /usr/local/lib; do [ -e "$lib/libvulkan.so.1" ] && vulkan=1; done
[ -n "$vulkan" ] || stop "This port needs Vulkan, and this system has none."

# The system's own libraries: PortMaster also brings older ones for older ports.
export LD_LIBRARY_PATH="$GAMEDIR/libs.${DEVICE_ARCH}:/usr/lib"
# PortMaster names the buttons by their letters. When it says nothing (on ROCKNIX
# until PortMaster has been opened once), the system's own list of pads does;
# without either SDL goes by places, and A and B change over.
case "$sdl_controllerconfig" in
  *,a:*) ;;
  *) for list in /storage/.config/SDL-GameControllerDB /usr/config/SDL-GameControllerDB "$controlfolder"; do
       [ -s "$list/gamecontrollerdb.txt" ] && export SDL_GAMECONTROLLERCONFIG_FILE="$list/gamecontrollerdb.txt" && break
     done ;;
esac
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
# ROCKNIX reads the sticks in steps of the ADC, Arch R in millivolts: 1.76 times as far.
[ -e /sys/bus/platform/drivers/rocknix-singleadc-joypad/odroidgo3-joypad ] && export SANDS_STICK_COUNTS=1
export SDL_VIDEO_DRIVER=wayland SDL_AUDIO_DRIVER=pulseaudio,dummy
# The picture is shown and the game computed side by side, vertices go to the GPU.
export RECOMP_HW_ASPECT=4:3 SANDS_ASYNC_PRESENT=1 RESOT_DEFER_PRESENT=1 RESOT_NATIVE_CPU_VSH=0 RECOMP_KERNEL_LOG_BUDGET=0
# No frame counter until it is asked for: L3 + R3, or Port Settings, Graphics.
[ -s conf/resot-options.ini ] || cp resot-options.ini conf/
# Saves and settings are for the player's eyes only.
umask 077
mkdir -p conf/saves/xbox-retail conf/logs

$ESUDO chmod +x "sands.${DEVICE_ARCH}"
pm_platform_helper "$GAMEDIR/sands.${DEVICE_ARCH}"
"./sands.${DEVICE_ARCH}" --game "$GAMEDIR/gamedata" --data "$GAMEDIR/conf"
pm_finish
