#!/bin/bash
# board.sh [OUT]: the store test for the board, STORETEST.NEO (default: work/STORETEST.NEO).
# Put it on the stick (or the PC link's disk) and run it: it writes STORE.RES there, which
#   python3 check.py STORE.RES graphics.gfx
# checks (graphics.gfx from core/basic/images, the same file as on the stick). On the board
# it also saves API 1,14 parts 0..7 (stacks, heap left, the last restart). Needs 64tass (or
# $TASS) and python3.
set -e
H=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$H/../../../.." && pwd)
TASS=${TASS:-64tass}
OUT=$(realpath -m "${1:-$H/work/STORETEST.NEO}")
mkdir -p "$H/work"
"$TASS" -q --mw65c02 --nostart -D BOARD=1 -o "$H/work/storetest-board.bin" "$H/storetest.asm"
cd "$H/work"                        # (the executable keeps the file name given)
python3 "$ROOT/core/basic/scripts/exec.py" storetest-board.bin@800 run@800 "-o$OUT"
echo "$OUT"
