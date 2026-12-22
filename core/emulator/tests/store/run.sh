#!/bin/bash
# Tests of the unified store (API group 12, functions 7..10) on the emulator.
#   run.sh [emulator] [base emulator]
# 1. storetest.asm: copy in, copy out, swap (also of the calling code), the bounds checks,
#    the ranges; it writes STORE.RES, which check.py checks.
# 2. If a base emulator (one built without the store) is given: reg.bsc, drawing, a .gfx
#    file, tiles and sprites, recorded for 400 frames by both; every frame must be the same.
# Needs 64tass (or $TASS) and python3. Runs without a window (SDL offscreen driver).
set -e
H=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$H/../../../.." && pwd)
NEO=${1:-$ROOT/bin/neo}
BASE=$2
TASS=${TASS:-64tass}
W=$H/work; rm -rf "$W"; mkdir -p "$W/disk"
export SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
cp "$ROOT/core/basic/images/graphics.gfx" "$W/disk/" 2>/dev/null || cp "$ROOT/core/emulator/storage/graphics.gfx" "$W/disk/"
"$TASS" -q --mw65c02 --nostart -o "$W/storetest.bin" "$H/storetest.asm"
timeout 120 "$NEO" "$W/storetest.bin@800" cold "path:$W/disk" exitonreset > "$W/storetest.log" 2>&1 || true
python3 "$H/check.py" "$W/disk/STORE.RES" "$W/disk/graphics.gfx" | tee "$W/storetest.txt"
grep -q "RESULT PASS" "$W/storetest.txt"
if [ -n "$BASE" ]; then
    python3 "$ROOT/bin/makebasic.zip" "$H/reg.bsc" -o"$W/reg.bas"
    for e in new base; do
        x=$NEO; [ $e = base ] && x=$BASE
        mkdir -p "$W/$e"; mkfifo "$W/$e/rec.rgb"
        python3 "$H/rec.py" "$W/$e/rec.rgb" 400 "$W/$e/frames" &
        p=$!
        timeout 300 "$x" "path:$W/disk" "$W/reg.bas@page" exec "record:$W/$e/rec" > "$W/$e/emu.log" 2>&1 &
        q=$!
        wait $p; sleep 0.5; kill $q 2>/dev/null || true; wait $q 2>/dev/null || true
        rm -f "$W/$e/rec.rgb" "$W/$e/rec.pcm"
    done
    n=$(wc -l < "$W/new/frames")
    if [ "$n" = 400 ] && cmp -s "$W/new/frames" "$W/base/frames"; then echo "REGRESSION PASS: $n frames the same"
    else echo "REGRESSION FAIL ($n frames)"; exit 1; fi
fi
