#!/usr/bin/env python3
# readrec.py FILE: decodes the rescue record saved with
#   picotool save -r 0x2003ff00 0x2003ff40 FILE --vid 0x2e8a --pid 0x0003
import sys, struct
w = struct.unpack('<16I', open(sys.argv[1], 'rb').read()[:64])
ok = w[0] == 0x5E5C0E50 and w[8] == (0x5E5C0E50 ^ w[1] ^ w[3] ^ w[4])
causes = {1: 'hard fault', 2: 'watchdog', 3: 'core 0 hung', 4: 'panic (pc: its text)'}  # 3 was the watchdog before A4
print('record', 'valid' if ok else 'NOT VALID (no record, or the boot loader used this RAM)')
print('cause %d %s, core %d, last mark %08x (stage %d, device %d, info %04x)' % (w[1], causes.get(w[1], '?'), w[2], w[3], w[3] >> 24, (w[3] >> 16) & 0xFF, w[3] & 0xFFFF))
print('pc %08x lr %08x sp %08x xpsr %08x' % (w[4], w[5], w[6], w[7]))
