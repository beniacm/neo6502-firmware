#!/usr/bin/env python3
# boardtest.py: the firmware's recovery paths tested on the board through the WiFi remote
# (Tali Forth 2's remote.fs on the Neo6502, neowifi.py on the PC), with the fault injection
# (API 1,15 Parameter:0 3; core/firmware/common/config/system/group1_system.inc).
#
#   boardtest.py [--neowifi PATH] TEST...      tests, each PASS or FAIL with what it read
#   boardtest.py [--neowifi PATH] soak N       N soft restarts, a file written before every
#                                              second one; the starts counted by outcome
#
# Tests: fail (a stick transfer fails once: recovered), silent (a transfer gets no answer:
# the time limit, the recoveries, the stick left out, then back after a restart), ladder1,
# ladder2, ladder3 (after a restart the stick seems silent for 1, 2, 3 tries: USB host
# again; the hub's ports off and on, and whether the hub switches their power; a board
# restart), seq (a data sequence error), api (an API call that does not come back: the
# 30 s watch), fault, panic (at the start's stage --stage, default 13, the storage wait),
# all (each of them in that order). Each test sets start switch 29 (the injection may
# fire) and puts the switches back to 0 at its end.
#
# Needs: the Neo6502 running Tali Forth 2 with the remote listening (remote: <PC>), its
# USB stick mounted, neowifi.py (in the Forth repository's examples/neo6502; give its path
# with --neowifi or NEOWIFI). A test writes INJTEST.BIN (4 KB) to the stick.
import os, re, subprocess, sys, time

NEOWIFI = os.environ.get("NEOWIFI", "neowifi.py")
STAGE = 13
MAGIC = (0x49, 0x4E, 0x4A, 0x21)                                # "INJ!"
SW_INJECT = 0x20000000
OUTCOME = {1: "stick", 2: "stick after host again", 3: "stick after board restarts",
           4: "given up", 5: "plain", 6: "PC link", 7: "restarting (ladder)", 8: "failed"}
CAUSE = {1: "hard fault", 2: "watchdog", 3: "hang", 4: "panic"}

WORDS = [                                                       # (one definition a line)
    ": q14 ( part -- ) $ff04 c! 14 $ff01 c! 1 $ff00 c! begin $ff00 c@ 0= until"
    " $ff02 c@ 8 0 do $ff0b i - c@ loop 9 0 do . loop ;",
    ": setp ( p7 .. p0 -- ) 8 0 do $ff04 i + c! loop ;",
    ": q15 ( p7 .. p0 -- ) setp 15 $ff01 c! 1 $ff00 c! begin $ff00 c@ 0= until"
    " $ff02 c@ 8 0 do $ff0b i - c@ loop 9 0 do . loop ;",
    ": lpn ( a u -- c ) dup pad c! pad 1+ swap move pad ;",
    ": wfile ( -- err ) s\" INJTEST.BIN\" lpn $ff04 ! $1000 $ff06 ! 4096 $ff08 !"
    " 3 $ff01 c! 3 $ff00 c! begin $ff00 c@ 0= until $ff02 c@ ;",
]


def neo(cmd, text, wait):
    d = os.path.dirname(os.path.abspath(NEOWIFI))
    try:
        r = subprocess.run([sys.executable, os.path.abspath(NEOWIFI), cmd, text, "--wait", str(wait)],
                           cwd=d, capture_output=True, text=True, timeout=wait + 30)
        return r.stdout + r.stderr
    except subprocess.TimeoutExpired:
        return ""


def alive():
    return " 3 " in neo("type", "decimal 1 2 + .", 3)


def wait_alive(longest):
    t0 = time.time()
    while time.time() - t0 < longest:
        time.sleep(6)
        if alive():
            return int(time.time() - t0)
    return None


def define():
    for w in WORDS:
        neo("run", w, 20)


def parts(*ns):                                                 # part -> [p0..p7, error]
    out = neo("run", "decimal " + " ".join('%d hex ." [" q14 ." ]" decimal' % n for n in ns), 30)
    got = re.findall(r"\[\s*((?:[0-9A-Fa-f]+\s+){8}[0-9A-Fa-f]+)\s*\]", out)
    if len(got) != len(ns):
        return None
    return {n: [int(x, 16) for x in g.split()] for n, g in zip(ns, got)}


def call15(p):                                                  # p0..p7 -> reply p0..p7 and error
    out = neo("run", "decimal " + " ".join(str(b) for b in reversed(p)) + ' hex ." [" q15 ." ]" decimal', 20)
    g = re.findall(r"\[\s*((?:[0-9A-Fa-f]+\s+){8}[0-9A-Fa-f]+)\s*\]", out)
    return [int(x, 16) for x in g[-1].split()] if g else None


def switches(v):
    return call15([1, 0, 0, 0, v & 255, (v >> 8) & 255, (v >> 16) & 255, v >> 24])


def arm(kind, arg=0):
    r = call15([3, kind, arg, 0] + list(MAGIC))
    return r is not None and r[8] == 0 and r[5] == kind


def wfile():
    out = neo("run", 'decimal ." [" wfile . ." ]"', 60)
    m = re.findall(r"\[\s*(\d+)\s*\]", out)
    return int(m[-1]) if m else None


def restart(longest=240):
    neo("type", "7 $ff01 c! 1 $ff00 c!", 3)
    t = wait_alive(longest)
    if t is not None:
        define()
    return t


def u32(p, i):
    return p[i] | p[i + 1] << 8 | p[i + 2] << 16 | p[i + 3] << 24


def hist(p8, p9):                                               # the newest history entry
    return "outcome %d (%s), devices/cause %d, lines $%02X, ladder $%02X, time/what $%04X, " \
           "requests/lr $%04X, mark %08X" % (p8[0], OUTCOME.get(p8[0], "?"), p8[1], p8[2], p8[3],
                                            p8[4] | p8[5] << 8, p8[6] | p8[7] << 8, u32(p9, 0))


def verdict(name, ok, evidence):
    print("%-8s %s  %s" % (name, "PASS" if ok else "FAIL", evidence))
    sys.stdout.flush()
    return ok


def prepare():
    if not alive():
        print("no answer from the Neo6502 (remote listening? neowifi.py's address?)")
        sys.exit(2)
    define()
    switches(SW_INJECT)


def finish():
    switches(0)
    call15([3, 0, 0, 0, 0, 0, 0, 0])                            # (nothing armed)


def t_stick(name, kind):
    if not arm(kind):
        return verdict(name, False, "not armed (firmware without injection, or the switch?)")
    err = wfile()
    r = parts(30, 31, 24)
    if r is None:
        return verdict(name, False, "no answer after the file write (error %s)" % err)
    p30, p31, p24 = r[30], r[31], r[24]
    ev = "write error %s; fired kind %d; tries %d result %d recoveries ok %d, %s %d; part 24: seq %d rec ok %d failed %d" % (
        err, p30[4], p31[0], p31[1], p31[2],
        {1: "failed", 2: "left out", 4: "seq errors"}[kind], p31[3], p24[0] | p24[1] << 8, p24[2], p24[3])
    if kind == 1:
        ok = p30[4] == 1 and p31[0] >= 2 and p31[1] == 0 and p31[2] >= 1 and err == 0
    elif kind == 4:
        ok = p30[4] == 4 and p31[3] >= 1 and p31[1] == 0 and err == 0
    else:
        ok = p30[4] == 2 and p31[0] == 3 and p31[1] != 0 and p31[3] == 1 and err != 0
        t = restart()                                           # the stick back for the next tests
        err2 = wfile() if t is not None else None
        ev += "; after a restart (%s s) the write gives %s" % (t, err2)
        ok = ok and err2 == 0
    return verdict(name, ok, ev)


def t_ladder(name, n):
    if not arm(3, n):
        return verdict(name, False, "not armed")
    t = restart(400)
    if t is None:
        return verdict(name, False, "no answer after the restart")
    r = parts(30, 31, 8, 9, 10, 11, 24)
    if r is None:
        return verdict(name, False, "no answer reading the parts")
    p31 = r[31]
    ev = "back in %d s; start ended %d (%s); newest: %s" % (t, p31[0], OUTCOME.get(p31[0], "?"), hist(r[8], r[9]))
    if n == 1:
        ok = r[30][4] == 3 and p31[0] == 2
    elif n == 2:
        ok = r[30][4] == 3 and p31[0] == 2 and (r[8][3] & 0x30) == 0x30
        ev += "; hub ports switched off %d, devices %d then %d while off: %s" % (
            p31[1], p31[2], p31[3],
            "the hub switches its ports' power" if p31[3] < p31[2] else
            "the devices stayed: the hub does not switch port power (or not for them)")
    else:
        ok = r[30][4] == 3 and p31[0] == 3 and r[10][0] == 7
        ev += "; before it: %s" % hist(r[10], r[11])
    return verdict(name, ok, ev)


def t_api(name):
    if not arm(5):
        return verdict(name, False, "not armed")
    neo("type", "1 .", 3)                                       # the next API call hangs
    t = wait_alive(150)
    if t is None:
        return verdict(name, False, "no answer within 150 s")
    define()
    r = parts(3, 4, 8, 9, 26)
    if r is None:
        return verdict(name, False, "no answer reading the parts")
    p3 = r[3]
    ev = "back in %d s; cause %d (%s), after the start %d, mark %08X (stage %d, call %d,%d); pc %08X; newest: %s" % (
        t, p3[0], CAUSE.get(p3[0], "?"), (p3[1] >> 1) & 1, u32(p3, 4), p3[7], p3[5], p3[4], u32(r[4], 0), hist(r[8], r[9]))
    ok = p3[0] == 3 and p3[7] == 26 and r[8][0] == 8 and r[8][1] == 3
    return verdict(name, ok, ev)


def t_start(name, kind, stage):
    if not arm(kind, stage):
        return verdict(name, False, "not armed")
    t = restart(400)
    if t is None:
        return verdict(name, False, "no answer after the restart")
    r = parts(3, 4, 8, 9, 26, 27, 28, 29, 30)
    if r is None:
        return verdict(name, False, "no answer reading the parts")
    p3 = r[3]
    regs = [u32(r[n], i) for n in (26, 27, 28, 29) for i in (0, 4)]
    ev = "back in %d s; cause %d (%s), mark %08X (stage %d); pc %08X lr %08X; newest: %s" % (
        t, p3[0], CAUSE.get(p3[0], "?"), u32(p3, 4), p3[7], u32(r[4], 0), u32(r[4], 4), hist(r[8], r[9]))
    if kind == 6:
        ok = p3[0] == 1 and p3[7] == stage and regs == [0x494E4A30 + i for i in range(8)]
        ev += "; r0..r7 " + " ".join("%08X" % x for x in regs)
    else:
        what = r[8][4] | r[8][5] << 8
        ok = p3[0] == 4 and p3[7] == stage and what == 0x6E49    # "In(jected panic)"
    ok = ok and r[8][0] == 8 and r[30][4] == kind
    return verdict(name, ok, ev)


TESTS = {
    "fail": lambda: t_stick("fail", 1),
    "silent": lambda: t_stick("silent", 2),
    "ladder1": lambda: t_ladder("ladder1", 1),
    "ladder2": lambda: t_ladder("ladder2", 2),
    "ladder3": lambda: t_ladder("ladder3", 3),
    "seq": lambda: t_stick("seq", 4),
    "api": lambda: t_api("api"),
    "fault": lambda: t_start("fault", 6, STAGE),
    "panic": lambda: t_start("panic", 7, STAGE),
}


def soak(n):
    if not alive():
        print("no answer from the Neo6502")
        sys.exit(2)
    define()
    count, fails = {}, 0
    for i in range(1, n + 1):
        kind = "no write"
        if i % 2 == 1:
            e = wfile()
            kind = "write %s" % e
        t = restart(300)
        if t is None:
            print("%s run %d (%s): NO ANSWER" % (time.strftime("%H:%M:%S"), i, kind))
            fails += 1
            break
        r = parts(8, 9, 3, 24)
        if r is None:
            print("%s run %d: no answer reading the parts" % (time.strftime("%H:%M:%S"), i))
            continue
        o = r[8][0]
        count[o] = count.get(o, 0) + 1
        print("%s run %d (%s): back in %d s; %s; part 24 seq %d rec %d/%d" % (
            time.strftime("%H:%M:%S"), i, kind, t, hist(r[8], r[9]), r[24][0] | r[24][1] << 8, r[24][2], r[24][3]))
        sys.stdout.flush()
    print("outcomes: " + ", ".join("%s %d" % (OUTCOME.get(k, k), v) for k, v in sorted(count.items())) +
          ("; no answer %d" % fails if fails else ""))
    return fails == 0 and set(count) <= {1}


def main():
    global NEOWIFI, STAGE
    a = sys.argv[1:]
    if "--neowifi" in a:
        i = a.index("--neowifi"); NEOWIFI = a[i + 1]; del a[i:i + 2]
    if "--stage" in a:
        i = a.index("--stage"); STAGE = int(a[i + 1]); del a[i:i + 2]
    if not a:
        sys.exit(__doc__ if __doc__ else open(__file__).read().split("import")[0])
    if a[0] == "soak":
        sys.exit(0 if soak(int(a[1])) else 1)
    names = list(TESTS) if a == ["all"] else a
    for n in names:
        if n not in TESTS:
            sys.exit("no test %s (%s)" % (n, ", ".join(TESTS)))
    prepare()
    ok = True
    try:
        for n in names:
            ok = TESTS[n]() and ok
            if not alive():
                t = wait_alive(240)
                if t is None:
                    print("the board does not answer: stopped")
                    sys.exit(2)
                define()
            switches(SW_INJECT)
    finally:
        finish()
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
