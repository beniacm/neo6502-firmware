#!/bin/bash
# NEOStrToD (common/sources/interface/strtod.c) against the C library's strtod, both built
# for the firmware's CPU with the same library and run under qemu-arm:
#   run.sh [random strings, default 3000000]
# A difference in the float the API gets or in where parsing stops fails. The library's
# double is not always the nearest one (some long strings close to half way between two
# doubles, and some subnormals); those differences are counted, and must not change the
# float. heapuse.c measures what the library's strtod keeps on the heap.
# Needs arm-none-eabi-gcc (or $ARMGCC), qemu-arm and python3.
set -e
H=$(cd "$(dirname "$0")" && pwd)
CC=${ARMGCC:-arm-none-eabi-gcc}
W=$H/work; mkdir -p "$W"
python3 "$H/gen.py" "$W/cases.txt"
$CC -mcpu=cortex-m0plus -mthumb -O2 --specs=rdimon.specs -I"$H/../../common/include" "$H/compare.c" "$H/../../common/sources/interface/strtod.c" -o "$W/compare.elf"
qemu-arm -cpu cortex-m0 "$W/compare.elf" "$W/cases.txt" ${1:-3000000} | tee "$W/result.txt"
$CC -mcpu=cortex-m0plus -mthumb -O2 --specs=rdimon.specs -Wl,--wrap=_malloc_r -Wl,--wrap=_calloc_r "$H/heapuse.c" -o "$W/heapuse.elf"
qemu-arm -cpu cortex-m0 "$W/heapuse.elf" | tail -1
grep -q "^total [0-9]* tests 0 fails" "$W/result.txt" && echo "STRTOD PASS"
