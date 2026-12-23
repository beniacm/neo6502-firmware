#!/usr/bin/env python3
# check.py STORE.RES graphics.gfx: prints every entry of the log and the verdict.
import sys
d = open(sys.argv[1], 'rb').read()
g = open(sys.argv[2], 'rb').read()
log, raw = d[:256], d[256:512]
bad = 0
names = {0: 'whole', 1: 'free now', 2: 'free always', 3: 'video free', 4: 'unknown'}
want = {}
used = 256 + (g[1] + g[2]) * 128 + g[3] * 512
used = (used + 3) & ~3
ranges = []
checks = 0
for i in range(0, 256, 4):
    n, kind, err, x = log[i:i+4]
    if n == 0 and kind == 0: break
    if kind == ord('R'):
        s = int.from_bytes(raw[x*8:x*8+4], 'little'); e = int.from_bytes(raw[x*8+4:x*8+8], 'little')
        ranges.append((n & 0x7f, err, s, e))
    else:
        ok = kind == ord('P')
        checks += 1
        bad += not ok
        print(f"check {n:2d} {'pass' if ok else 'FAIL'} (error byte {err})")
S = ranges[0][3] if ranges else 0x20000                    # the store's size, as range 0 says
expect = [(0,0,0,S),(1,0,76800,S),(2,0,109568,S),(3,0,0,0),(4,1,0,0),
          (1,0,76800+used,S),(3,0,0,60416),(3,0,0,39936),(3,0,0,76800),(3,0,0,0)]
labels = ['','','','320x240','','after loading graphics.gfx','mode 7','mode 8','mode 9','mode off']
for k, (r, w) in enumerate(zip(ranges, expect)):
    ok = r == w
    bad += not ok
    print(f"range {r[0]} ({names[r[0]]}{', '+labels[k] if labels[k] else ''}): error {r[1]} ${r[2]:05X}..${r[3]:05X} {'pass' if ok else 'FAIL, wanted %r' % (w,)}")
if len(ranges) != len(expect): bad += 1; print("FAIL: ranges logged", len(ranges))
CHECKS = 54                                                # storetest.asm's checks
if checks != CHECKS: bad += 1; print(f"FAIL: {checks} checks logged, wanted {CHECKS}")
hdr = d[0x180:0x184]
print("gfx header read through the store:", hdr.hex(), "file:", g[:4].hex(), 'pass' if hdr == g[:4] else 'FAIL')
bad += hdr != g[:4]
print(f"store size {S} bytes")
b = d[0x1C0:0x1D8]                                         # API 1,14 parts 0, 1, 2, at the end
w = lambda o: b[o] | (b[o+1] << 8)
print(f"build (API 1,14): store {int.from_bytes(b[0:4],'little')} bytes, switches ${w(4):04X}, heap left {w(6)};"
      f" stacks: core 0 {w(8)} of {w(10)}, core 1 {w(12)} of {w(14)};"
      f" line buffers {b[16]}, UART {b[17]*256}, USB serial {b[18]*256}, drives {b[19]}, alarms {b[20]},"
      f" LUNs {b[21]}, CDC {b[22]*16}/{b[23]*16}")
print("RESULT", "PASS" if bad == 0 else f"{bad} FAILED")
