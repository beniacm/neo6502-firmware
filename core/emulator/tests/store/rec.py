#!/usr/bin/env python3
# Read N frames of 320x240 RGB24 from the emulator's record: fifo; write one md5 a frame,
# and keep the last frame as a PNG (if Pillow is there). Closing the fifo ends the emulator.
import sys, hashlib
fifo, n, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
FS = 320 * 240 * 3
last = None
with open(fifo, 'rb') as f, open(out, 'w') as o:
    for i in range(n):
        b = f.read(FS)
        while len(b) < FS:
            m = f.read(FS - len(b))
            if not m: break
            b += m
        if len(b) < FS: break
        o.write(f"{i} {hashlib.md5(b).hexdigest()}\n")
        last = b
if last:
    open(out + '.last.rgb', 'wb').write(last)
    try:
        from PIL import Image
        Image.frombytes('RGB', (320, 240), last).save(out + '.png')
    except Exception:
        pass
