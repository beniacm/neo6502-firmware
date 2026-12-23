#!/bin/bash
# build.sh DIR [cmake -D...]: a firmware build in a fresh core/firmware/build/DIR (the USB stick
# image unless -DSTORAGE_TYPE=SDCARD is given), then its RAM figures (ramfig.py).
#   NEO_LOCAL_DEPS  a directory with pico-sdk, tinyusb and PicoDVI in it (default:
#              devtools/deps); see devtools/README.md for the versions. Without it CMake
#              downloads them at the pinned commits (into NEO_DEPS_DIR if that is set).
#   On the PATH: arm-none-eabi-gcc (and -nm, -size), cmake, make, python3, 64tass.
# Examples: build.sh usb                     the default (the configuration that runs on the board)
#           build.sh trace -DNEO_BOOT_TRACE=ON  with the start-up marks
#           build.sh sd -DSTORAGE_TYPE=SDCARD -DNEO_STORE_SIZE=0x1E800   the SD card image (122 KB store)
#           build.sh flash -DNEO_HOST_IRQ_FLASH=ON -DNEO_UART_RX=2048
set -e
H=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$H/.." && pwd)
F=$ROOT/core/firmware
B=$1; shift
[ -n "$B" ] || { echo "usage: build.sh DIR [cmake -D...]"; exit 1; }
DEPS=${NEO_LOCAL_DEPS:-$H/deps}
if [ -d "$DEPS/pico-sdk" ]; then
    export PICO_SDK_PATH=$DEPS/pico-sdk PICO_TINYUSB_PATH=$DEPS/tinyusb PICO_DVI_PATH=$DEPS/PicoDVI
    export PICO_SDK_FETCH_FROM_GIT=0
fi
LOG=$F/build/$B.log
cd "$F"
make -s -C ../kernel > /dev/null
make -s -C common > /dev/null
rm -rf "build/$B"; mkdir -p build
if cmake -B "build/$B" -DSTORAGE_TYPE=USB "$@" > "$LOG" 2>&1 && cmake --build "build/$B" --parallel >> "$LOG" 2>&1; then
    python3 "$H/ramfig.py" "build/$B/sources/firmware.elf"
    echo "image: $F/build/$B/sources/firmware.uf2 (log: $LOG)"
else
    grep -E "error|overflow|not within region" "$LOG" | head; echo "failed, see $LOG"; exit 1
fi
