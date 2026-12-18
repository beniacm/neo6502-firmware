#!/usr/bin/env python3
"""wavinfo.py file.wav ... : level, pitch over time and left/right of a recording"""
import sys, wave, math
import numpy as np
def load(f):
    w = wave.open(f); n = w.getnframes(); a = np.frombuffer(w.readframes(n), dtype='<i2').reshape(-1, w.getnchannels()).astype(float)
    return a, w.getframerate()
def pitch(x, rate):
    n = len(x); s = np.abs(np.fft.rfft(x * np.hanning(n)))
    if s.max() < 1: return 0
    lim = s.max() * 0.25
    k = next((i for i in range(2, len(s) - 1) if s[i] > lim and s[i] >= s[i-1] and s[i] >= s[i+1]), 0)
    if k == 0: return 0
    a, b, c = np.log(s[k-1] + 1e-9), np.log(s[k]), np.log(s[k+1] + 1e-9)
    return (k + 0.5 * (a - c) / (a - 2*b + c)) * rate / n
if __name__ == '__main__':
    for f in sys.argv[1:]:
        a, rate = load(f); step = rate // 4
        print(f, 'rate', rate, 'peak', int(np.abs(a).max()), 'rms L %d R %d' % (np.sqrt((a[:, 0] ** 2).mean()), np.sqrt((a[:, 1] ** 2).mean())))
        print('  ', ' '.join('%d:%.0f' % (np.sqrt((a[i:i+step, 0] ** 2).mean()), pitch(a[i:i+step].sum(1), rate)) for i in range(0, len(a) - step + 1, step)))
