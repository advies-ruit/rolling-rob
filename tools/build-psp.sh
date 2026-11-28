#!/bin/sh
# The PSP / PS Vita (Adrenaline) build: EBOOT.PBP, with the pspdev toolchain
# (https://github.com/pspdev/pspdev; SDL2 from its packages).
#   tools/build-psp.sh [build_dir]            default: build-psp
# Needs PSPDEV set and $PSPDEV/bin on PATH (the pspdev Docker image has both).
# The PSP needs one change in LVGL's SDL driver (tools/psp/lvgl-sdl-psp.patch,
# applied here if it is not yet). tools/package-psp.sh then makes the folder
# that goes on the memory stick.
set -e
B=${1:-build-psp}
[ -n "$PSPDEV" ] || [ ! -d /usr/local/pspdev ] || PSPDEV=/usr/local/pspdev
[ -n "$PSPDEV" ] || { echo "PSPDEV is not set (the pspdev toolchain)"; exit 1; }
export PSPDEV
PATH="$PSPDEV/bin:$PATH"
P=tools/psp/lvgl-sdl-psp.patch
if ! grep -q "Rolling Rob: SDL's PSP renderer" third_party/lvgl/src/drivers/sdl/lv_sdl_sw.c; then
    if command -v git >/dev/null 2>&1; then git -C third_party/lvgl apply "../../$P"
    else (cd third_party/lvgl && patch -p1 < "../../$P"); fi
fi
G=
command -v ninja >/dev/null 2>&1 && G="-G Ninja"
psp-cmake -S . -B "$B" $G -DCMAKE_BUILD_TYPE=Release -DROLLING_ROB_TARGET=SIM -DROLLING_ROB_SIM_ZOOM=1 -DROLLING_ROB_TESTS=OFF \
    ${RR_VERSION:+-DROLLING_ROB_VERSION="$RR_VERSION"}
cmake --build "$B" --target rolling_rob_sim -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu)"
ls -l "$B/EBOOT.PBP"
