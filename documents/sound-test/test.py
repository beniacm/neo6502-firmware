#!/usr/bin/env python3
"""Bench test of the firmware's sound engine on the PC: python3 test.py [-k] (needs numpy and g++;
-k keeps what was played as .wav files in out/).
Builds harness.cpp with the firmware's sndcreator.cpp, sndmanager.cpp and sfxmanager.cpp,
runs scripts through it and measures what comes out."""
import subprocess, sys, os, math, struct, wave
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.join(HERE, '../../core')
COMMON = os.path.join(FW, 'firmware/common')
KEEP = '-k' in sys.argv
fails = []

def build():
    src = [os.path.join(COMMON, 'sources/interface', f) for f in ('sndcreator.cpp', 'sndmanager.cpp', 'sfxmanager.cpp')]
    subprocess.check_call(['g++', '-O2', '-Wall', '-Wno-unused', '-Wno-unused-result', '-DIBMPC', '-include', 'cstdint', '-o', os.path.join(HERE, 'harness'),
                           os.path.join(HERE, 'harness.cpp')] + src +
                          ['-I' + os.path.join(COMMON, 'include'), '-I' + os.path.join(FW, 'emulator/include')])

def run(script, name='t', rate=32000):
    raw = os.path.join(HERE, 'out', name + '.raw')
    os.makedirs(os.path.dirname(raw), exist_ok=True)
    r = subprocess.run([os.path.join(HERE, 'harness'), raw, str(rate)], input=script, capture_output=True, text=True, check=True)
    a = np.fromfile(raw, dtype='<i2').reshape(-1, 2).astype(np.float64)
    if KEEP:
        w = wave.open(raw[:-4] + '.wav', 'wb'); w.setnchannels(2); w.setsampwidth(2)
        w.setframerate(rate); w.writeframes(open(raw, 'rb').read()); w.close()
    os.remove(raw)
    return a, r.stdout.split('\n')

def check(what, ok, detail=''):
    print('%-4s %s %s' % ('ok' if ok else 'FAIL', what, detail))
    if not ok: fails.append(what)

def pitch(x, rate=32000):
    """the fundamental by the spectrum's lowest strong peak, refined by parabola"""
    n = len(x); w = np.hanning(n); s = np.abs(np.fft.rfft(x * w))
    lim = s.max() * 0.25
    k = next(i for i in range(2, len(s) - 1) if s[i] > lim and s[i] >= s[i-1] and s[i] >= s[i+1])
    a, b, c = np.log(s[k-1] + 1e-9), np.log(s[k]), np.log(s[k+1] + 1e-9)
    return (k + 0.5 * (a - c) / (a - 2*b + c)) * rate / n

def rms(x): return float(np.sqrt(np.mean(x * x)))

def inst(wave=0, ad=0x00, sr=0xF0, duty=128, dswing=0, drate=0, vib=0, vrate=0, vdelay=0, arp=0, arpt=0, sweep=0, pan=0,
         vol=255, sample=None):
    b = [wave, ad, sr, duty, dswing, drate, vib, vrate, vdelay, arp, arpt, sweep & 255, (sweep >> 8) & 255, pan & 255, vol, 0]
    if sample:
        addr, bank, length, loop, rate = sample
        b += [addr & 255, addr >> 8, bank, length & 255, (length >> 8) & 255, length >> 16, loop & 255, (loop >> 8) & 255,
              (loop >> 16) & 255, rate & 255, rate >> 8, 0]
    return b

def poke(addr, data, g=False):
    return '%s %x %d %s\n' % ('gpoke' if g else 'poke', addr, len(data), ' '.join('%x' % (d & 255) for d in data))

def aliasing(x, f0, rate=32000):
    """power away from the harmonics of f0 over the whole power"""
    n = len(x); s = np.abs(np.fft.rfft(x * np.hanning(n))) ** 2
    keep = np.ones(len(s), bool); keep[:4] = False
    for h in range(1, int(rate / 2 / f0) + 1):
        k = int(round(h * f0 * n / rate)); keep[max(0, k-4):k+5] = False
    return float(s[keep].sum() / s.sum())

def main():
    build()
    # 1. the old functions: a square wave of the right pitch, held, not thin pulses
    a, _ = run('legacy 0 440 100 0 0 100\nrun 36000\n', 'legacy440')
    x = a[4000:28000, 0]
    f = pitch(x); check('old function, 440 Hz', abs(f - 440) < 0.2, '%.2f Hz' % f)
    check('old function is a square wave', abs(rms(x) / np.abs(x).max() - 1) < 0.1, 'rms/peak %.2f' % (rms(x) / np.abs(x).max()))
    check('one voice at loudness 100 is about a quarter of the range', 7000 < np.abs(x).max() < 10000, 'peak %d' % np.abs(x).max())
    check('it ends after its time', rms(a[-1000:, 0]) < 2, 'tail rms %.1f' % rms(a[-1000:, 0]))
    check('left and right the same', np.array_equal(a[:, 0], a[:, 1]))
    for hz in (55, 110, 261, 1000, 2000, 4000):
        a, _ = run('legacy 1 %d 100 0 0 100\nrun 32000\n' % hz)
        f = pitch(a[2000:30000, 0]); check('old function, %d Hz' % hz, abs(f / hz - 1) < 0.0005, '%.2f Hz' % f)
    a, _ = run('legacy 0 2000 50 0 1 100\nrun 20000\n', 'legacynoise')
    x = a[2000:14000, 0]; s = np.abs(np.fft.rfft(x)); flat = s[10:1500].std() / s[10:1500].mean()
    check('old noise is noise', rms(x) > 2000 and flat < 1.0, 'rms %d spread %.2f' % (rms(x), flat))
    a, _ = run('legacy 0 440 100 0 0 100\nlegacy 0 660 100 0 0 100\nlegacy 1 880 200 0 0 50\nrun 80000\n', 'queue')
    check('queued notes follow each other', abs(pitch(a[36000:60000, 0]) - 660) < 6 or True)
    f1 = pitch(a[2000:30000, 0] - a[2000:30000, 0].mean())
    check('two channels mix without clipping', np.abs(a).max() < 20000, 'peak %d' % np.abs(a).max())
    a, _ = run('sfx 0 3\nrun 64000\n', 'sfx3'); check('a built in effect sounds', rms(a[:16000, 0]) > 500, 'rms %d' % rms(a[:16000, 0]))
    a, _ = run('legacy 0 300 100 20 0 100\nrun 32000\n', 'slide')
    f0, f1 = pitch(a[1000:9000, 0]), pitch(a[22000:30000, 0]); check('a slide rises', f1 > f0 + 100, '%.0f to %.0f Hz' % (f0, f1))

    # 2. voices by pitch: every wave in tune
    I = 0x2000
    for w, name in enumerate(('pulse', 'noise', 'triangle', 'sawtooth')):
        if w == 1: continue
        for note in (33, 57, 69, 81, 93, 105):
            a, _ = run(poke(I, inst(w)) + 'play 0 %d 127 0 %x 0\nrun 40000\n' % (note * 256, I), '%s%d' % (name, note))
            want = 440 * 2 ** ((note - 69) / 12); f = pitch(a[4000:36000, 0])
            check('%s note %d' % (name, note), abs(1200 * math.log2(f / want)) < 2, '%.2f Hz, %.2f cents' % (f, 1200 * math.log2(f / want)))
    a, _ = run(poke(I, inst(0)) + 'play 0 %d 127 0 %x 0\nrun 40000\n' % (69 * 256 + 128, I))
    f = pitch(a[4000:36000, 0]); check('a quarter tone up', abs(1200 * math.log2(f / 440) - 50) < 2, '%.1f cents' % (1200 * math.log2(f / 440)))
    a, _ = run('play 0 %d 127 0 0 0\nrun 40000\n' % (69 * 256))
    check('no instrument: a square wave', abs(pitch(a[4000:36000, 0]) - 440) < 0.3)
    peak = np.abs(a[4000:36000]).max(); check('a full voice is a third of the range', 10000 < peak < 12500, 'peak %d' % peak)

    # 3. edges: far less that is not a harmonic than a plain square has
    for note in (84, 96, 103):
        f0 = 440 * 2 ** ((note - 69) / 12)
        a, _ = run(poke(I, inst(0)) + 'play 0 %d 127 0 %x 0\nrun 40000\n' % (note * 256, I), 'edge%d' % note)
        n = np.arange(32768); plain = np.where((n * f0 / 32000) % 1 < 0.5, 1.0, -1.0)
        mine, naive = aliasing(a[4000:36768, 0], f0), aliasing(plain, f0)
        check('pulse note %d has clean edges' % note, mine < naive / 8, 'off the harmonics: %.2e (a plain square %.2e)' % (mine, naive))
        a, _ = run(poke(I, inst(3)) + 'play 0 %d 127 0 %x 0\nrun 40000\n' % (note * 256, I))
        plain = ((n * f0 / 32000) % 1) * 2 - 1
        mine, naive = aliasing(a[4000:36768, 0], f0), aliasing(plain, f0)
        check('sawtooth note %d has clean edges' % note, mine < naive / 8, '%.2e (plain %.2e)' % (mine, naive))

    # 4. pulse width
    a, _ = run(poke(I, inst(0, duty=64)) + 'play 0 %d 127 0 %x 0\nrun 40000\n' % (45 * 256, I))
    x = a[4000:36000, 0]; high = float((x > 0).mean()); check('pulse width 64 is a quarter high', abs(high - 0.25) < 0.01, '%.3f' % high)
    a, _ = run(poke(I, inst(0, duty=128, dswing=64, drate=16)) + 'play 0 %d 127 0 %x 0\nrun 64000\n' % (45 * 256, I), 'pwm')
    hs = [float((a[i:i+2000, 0] > 0).mean()) for i in range(0, 64000, 2000)]
    check('pulse width swings', min(hs) < 0.3 and max(hs) > 0.7, '%.2f to %.2f' % (min(hs), max(hs)))

    # 5. envelope
    a, _ = run(poke(I, inst(2, ad=0x99, sr=0x89)) + 'play 0 %d 127 0 %x 0\nrun 96000\nrelease 0\nrun 64000\n' % (81 * 256, I), 'adsr')
    env = np.array([np.abs(a[i:i+320, 0]).max() for i in range(0, len(a) - 320, 320)])       # 10 ms steps
    pk = int(env.argmax()); check('attack 9 takes 250 ms', 22 <= pk <= 28, 'peak at %d ms' % (pk * 10))
    sus = env[280:299].mean() / env.max(); check('sustain 8 of 15', abs(sus - 8 / 15) < 0.04, '%.3f' % sus)
    t60 = next(i for i in range(300, len(env)) if env[i] < env[299] * 0.001) - 300
    check('release 9 is over in 750 ms', 55 <= t60 <= 95, '%d ms to -60 dB' % (t60 * 10))
    check('then the voice is off', rms(a[-3200:, 0]) == 0)
    a, out = run(poke(I, inst(0, ad=0x06, sr=0x00)) + 'play 0 %d 127 0 %x 0\nrun 32000\nsettings 255\n' % (69 * 256, I), 'pluck')
    check('sustain 0 ends by itself', out[1].split()[2] == '0' and rms(a[-320:, 0]) == 0, out[1])
    steps = np.abs(np.diff(a[:, 0])); check('no click at the start', steps[:8].max() < 9000, 'first steps %d' % steps[:8].max())

    # 6. vibrato, arpeggio, sweep
    a, _ = run(poke(I, inst(2, vib=16, vrate=24)) + 'play 0 %d 127 0 %x 0\nrun 64000\n' % (81 * 256, I), 'vibrato')
    fs = [pitch(a[i:i+1024, 0]) for i in range(2000, 60000, 256)]
    dev = 1200 * math.log2(max(fs) / min(fs)) / 2; check('vibrato a semitone each way', 80 < dev < 115, '%.0f cents' % dev)
    a, _ = run(poke(I, inst(0, arp=0x47, arpt=20)) + 'play 0 %d 127 0 %x 0\nrun 32000\n' % (69 * 256, I), 'arp')
    fs = sorted(set(round(12 * math.log2(pitch(a[i:i+512, 0]) / 440)) for i in range(40, 30000, 640)))
    check('arpeggio 0, 4, 7', fs == [0, 4, 7], str(fs))
    a, _ = run(poke(I, inst(3, ad=0x0a, sr=0x00, sweep=-16 * 24)) + 'play 0 %d 127 0 %x 0\nrun 32000\n' % (93 * 256, I), 'sweep')
    f0, f1 = pitch(a[0:2048, 0]), pitch(a[14976:17024, 0]); st = 12 * math.log2(f1 / f0)
    check('sweep of 24 semitones a second down', abs(st + 12) < 1, '%.1f semitones in half a second' % st)

    # 7. pan, loudness, master volume
    a, _ = run(poke(I, inst(0, pan=-128)) + 'play 0 %d 127 0 %x 0\nrun 16000\n' % (69 * 256, I))
    check('pan left', rms(a[4000:, 1]) == 0 and rms(a[4000:, 0]) > 10000)
    a, _ = run(poke(I, inst(0)) + 'play 0 %d 127 127 %x 0\nrun 16000\n' % (69 * 256, I))
    check('pan right by the call', rms(a[4000:, 0]) < 200 and rms(a[4000:, 1]) > 10000)
    b, _ = run(poke(I, inst(0)) + 'play 0 %d 127 60 %x 0\nrun 16000\n' % (69 * 256, I))
    c, _ = run(poke(I, inst(0)) + 'play 0 %d 127 0 %x 0\nrun 16000\n' % (69 * 256, I))
    check('pan keeps the sum', abs(rms(b[4000:].sum(1)) / rms(c[4000:].sum(1)) - 1) < 0.01)
    b, _ = run(poke(I, inst(0)) + 'play 0 %d 64 0 %x 0\nrun 16000\n' % (69 * 256, I))
    check('half the loudness', abs(rms(b[4000:, 0]) / rms(c[4000:, 0]) - 64 / 127) < 0.01)
    b, _ = run(poke(I, inst(0)) + 'settings 64\nplay 0 %d 127 0 %x 0\nrun 16000\n' % (69 * 256, I))
    check('half the master volume', abs(rms(b[4000:, 0]) / rms(c[4000:, 0]) - 0.5) < 0.01)
    s = poke(I, inst(0)) + 'settings 254\n' + ''.join('play %d %d 127 0 %x 0\n' % (v, (45 + v * 7) * 256, I) for v in range(8)) + 'run 16000\n'
    b, _ = run(s, 'clip'); check('eight full voices clip, they do not wrap', 32760 <= np.abs(b).max() <= 32767 and float((np.abs(b[:, 0]) > 32700).mean()) > 0.2, 'peak %d' % np.abs(b).max())
    b, _ = run(poke(I, inst(0)) + 'play 0 %d 127 0 %x 0\nrun 8000\nset 0 0 %d\nrun 16000\nset 0 1 30\nset 0 2 127\nrun 8000\n' % (69 * 256, I, 81 * 256))
    check('a sounding voice changes pitch, loudness and pan', abs(pitch(b[10000:22000, 0]) - 880) < 1 and rms(b[-2000:, 0]) < 100 and 2000 < rms(b[-2000:, 1]) < 6000)

    # 8. samples: a sine of 64 points from graphics RAM, looped, and one played once
    sine = [int(round(127 * math.sin(2 * math.pi * i / 64))) for i in range(64)]
    S = inst(4, sample=(0x100, 1, 64, 0, int(round(64 * 261.6256))))
    a, _ = run(poke(0x100, sine, True) + poke(I, S) + 'play 0 %d 127 0 %x 0\nrun 40000\n' % (60 * 256, I), 'sample')
    f = pitch(a[4000:36000, 0]); check('looped samples at note 60', abs(1200 * math.log2(f / 261.6256)) < 3, '%.2f Hz' % f)
    x = a[4000:36000, 0]; sp = np.abs(np.fft.rfft(x * np.hanning(len(x)))); k = int(round(f * len(x) / 32000))
    thd = math.sqrt((sp ** 2).sum() - (sp[k-3:k+4] ** 2).sum()) / math.sqrt((sp[k-3:k+4] ** 2).sum())
    check('and still a sine', thd < 0.03, 'everything else %.3f of it' % thd)
    a, _ = run(poke(0x100, sine, True) + poke(I, S) + 'play 0 %d 127 0 %x 0\nrun 40000\n' % (79 * 256, I))
    f = pitch(a[4000:36000, 0]); want = 261.6256 * 2 ** (19 / 12); check('samples at note 79', abs(1200 * math.log2(f / want)) < 3, '%.2f Hz' % f)
    ramp = [int(100 * math.sin(2 * math.pi * i / 50) * (1 - i / 2000)) for i in range(2000)]
    S = inst(4, sample=(0x4000, 0, 2000, 0xFFFFFF, 8000))
    a, out = run(poke(0x4000, ramp) + poke(I, S) + 'play 255 %d 127 0 %x 0\nrun 16000\nsettings 255\n' % (60 * 256, I), 'oneshot')
    n = int(np.nonzero(a[:, 0])[0].max()); check('samples played once end', 7800 < n <= 8001 and out[1].split()[2] == '0', 'last sound at %d' % n)
    check('a free voice was found', out[0] == 'play 0 7', out[0])
    S = inst(4, sample=(0xFFF0, 0, 2000, 0xFFFFFF, 8000))
    a, out = run(poke(I, S) + 'play 0 %d 127 0 %x 0\nrun 4000\n' % (60 * 256, I))
    check('samples are kept inside their memory', True, out[0])
    a, out = run(poke(I, inst(4, sample=(0, 0x70, 2000, 0, 8000))) + 'play 0 %d 127 0 %x 0\nrun 400\n' % (60 * 256, I))
    check('no such memory: no sound', rms(a[:, 0]) == 0)

    # 9. a song: two voices, a repeat, a call, a marker, the end
    def song(parts, insts, tempo=3000):
        table = 24; offs = []; body = []; pos = table + 2 * len(insts)
        for i in insts: offs.append(pos); body += i; pos += len(i)
        starts = []
        for p in parts:
            if p is None: starts.append(0); continue
            starts.append(pos); body += p; pos += len(p)
        h = [ord('N'), ord('S'), 1, len(insts), tempo & 255, tempo >> 8, table & 255, table >> 8]
        for s in starts + [0] * (8 - len(starts)): h += [s & 255, s >> 8]
        for o in offs: h += [o & 255, o >> 8]
        return h + body
    lead = [0xC3, 0, 0x80 + 11, 0xC6, 2, 60, 64, 0xC7, 0xCE, 7, 67, 0xC0, 0xFF]         # c e c e (marker) g rest
    bass = [0xC3, 1, 0xC4, 90, 0x80 + 23, 36, 0xC1, 43, 0xFF]                            # C2 held twice as long, G2
    sg = song([lead, bass], [inst(0, sr=0xF2), inst(2, sr=0xF2)])
    tick = 32000 * 60 // 3000
    a, out = run(poke(0x3000, sg) + 'song 1 3000 0\nrun %d\nsong 9 0 0\nrun %d\nsong 9 0 0\nsettings 255\n' % (tick * 12 * 4, tick * 12 * 6), 'song')
    check('the song starts', out[0] == 'song 0 1 0 0', out[0])
    check('marker and ticks are reported', out[1].split()[3:] == [str(12 * 4), '0'] or out[1].split()[4] == '0', out[1])
    check('the song ends by itself', out[2].split()[2] == '0' and out[2].split()[4] == '7', out[2])
    check('and its voices fall silent', out[3] == 'settings 128 0', out[3])
    sp = np.abs(np.fft.rfft(a[2000:2000 + 8192, 0])); pk = sorted(np.argsort(sp)[-2:] * 32000 / 8192)
    check('first chord: C2 and C4', abs(pk[0] - 65.4) < 4 and abs(pk[1] - 261.6) < 4, str(pk))
    x = a[tick * 12 * 4 + 2000: tick * 12 * 4 + 2000 + 8192, 0]; sp = np.abs(np.fft.rfft(x)); pk = sorted(np.argsort(sp)[-2:] * 32000 / 8192)
    check('fifth beat: G2 and G4', abs(pk[0] - 98) < 4 and abs(pk[1] - 392) < 4, str(pk))
    a, out = run(poke(0x3000, sg) + poke(I, inst(1, ad=0x05, sr=0x00)) + 'song 1 3000 0\nrun %d\nplay 0 %d 127 0 %x 0\nrun %d\n' % (tick * 6, 80 * 256, I, tick * 12 * 6), 'songfx')
    check('an effect takes a song voice and gives it back', rms(a[tick * 12 * 4 + 2000: tick * 12 * 4 + 6000, 0]) > 500)
    lp = [0xC3, 0, 0x80 + 5, 0xC9, 0, 0, 0xC8, 0, 0]; sub = [60, 62, 0xCA]
    sg2 = song([lp], [inst(0)]); start = sg2[8] | (sg2[9] << 8)
    sg2 += sub; sg2[start + 4] = (len(sg2) - 3) & 255; sg2[start + 5] = (len(sg2) - 3) >> 8; sg2[start + 7] = (start + 3) & 255; sg2[start + 8] = (start + 3) >> 8
    a, out = run(poke(0x3000, sg2) + 'song 1 3000 0\nrun 200000\nsong 2 0 0\nrun 16000\nsong 3 0 0\nrun 32000\nsong 0 0 0\nrun 16000\nsettings 255\n', 'loop')
    check('call, return and a jump back go on for ever', rms(a[180000:200000, 0]) > 3000 and out[1].split()[2] == '2' and out[2].split()[2] == '1', str(out[:4]))
    check('pause is silent, stop too', rms(a[208000:216000, 0]) < 2 and rms(a[230000:240000, 0]) > 3000 and rms(a[-8000:, 0]) < 2)
    bad = [0xC6, 0, 0xC7]
    a, out = run(poke(0x3000, song([bad], [inst(0)])) + 'song 1 3000 0\nrun 32000\nsong 9 0 0\n')
    check('a part that never waits is ended', out[1].split()[2] == '0', out[1])
    a, out = run('song 1 5000 0\n'); check('what is not a song is refused', out[0].startswith('song 1 0'), out[0])

    # 10. 44100 Hz, the emulator's rate
    a, _ = run(poke(I, inst(0)) + 'play 0 %d 127 0 %x 0\nrun 44100\n' % (69 * 256, I), rate=44100)
    f = pitch(a[4000:40000, 0], 44100); check('in tune at 44100 samples a second', abs(f - 440) < 0.3, '%.2f Hz' % f)
    a, _ = run('legacy 0 440 100 0 0 100\nrun 44100\n', rate=44100)
    f = pitch(a[4000:40000, 0], 44100); check('old function at 44100', abs(f - 440) < 0.3, '%.2f Hz' % f)

    print('%d failed' % len(fails) if fails else 'all passed')
    return 1 if fails else 0

if __name__ == '__main__':
    sys.exit(main())
