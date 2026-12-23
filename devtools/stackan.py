#!/usr/bin/env python3
# stackan.py DIS ROOT [ROOT...] [--extra name=bytes,...] [--edge from=to,...]
# Worst stack depth from each root, from an objdump -d listing of the final elf.
# Frame = all push lists + sub sp,#n + add sp,rX (negative literal). Calls = bl, b to
# another function (counted as a call, conservative), veneers followed to their target.
# Indirect calls (blx rN) are listed; give their targets with --edge.
import re, sys, collections
dis = sys.argv[1]
args = sys.argv[2:]
roots, extra, edges_add, show, cut = [], {}, collections.defaultdict(set), False, set()
i = 0
while i < len(args):
    a = args[i]
    if a == '--extra':
        for kv in args[i+1].split(','):
            k, v = kv.split('='); extra[k] = int(v)
        i += 2; continue
    if a == '--edge':
        for kv in args[i+1].split(','):
            k, v = kv.split('='); edges_add[k].add(v)
        i += 2; continue
    if a == '--cut':
        cut = set(args[i+1].split(',')); i += 2; continue
    if a == "--to":
        i += 2; continue
    if a == "--indirect":
        show = True; i += 1; continue
    roots.append(a); i += 1

hdr = re.compile(r'^([0-9a-f]+) <(.+)>:$')
ins = re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$')
funcs = collections.OrderedDict(); cur = None; words = {}
for line in open(dis):
    line = line.rstrip('\n')
    m = hdr.match(line)
    if m:
        cur = m.group(2); funcs[cur] = {'addr': int(m.group(1), 16), 'ins': []}; continue
    m = ins.match(line)
    if m and cur:
        a = int(m.group(1), 16); op = m.group(2); rest = m.group(3)
        funcs[cur]['ins'].append((a, op, rest))
        if op == '.word':
            try: words[a] = int(rest.split()[0], 16)
            except ValueError: pass
addr2name = {f['addr']: n for n, f in funcs.items()}

frame, calls, indirect, dynamic = {}, collections.defaultdict(set), collections.defaultdict(int), set()
for n, f in funcs.items():
    fr = 0; lastldr = {}
    for a, op, rest in f['ins']:
        if op.startswith('push'):
            regs = rest[rest.find('{')+1:rest.find('}')]
            cnt = 0
            for r in regs.split(','):
                r = r.strip()
                if '-' in r:
                    x, y = r.split('-'); cnt += int(y[1:]) - int(x[1:]) + 1
                elif r: cnt += 1
            fr += 4 * cnt
        elif op.startswith('sub') and rest.startswith('sp, #'):
            fr += int(rest.split('#')[1].split()[0], 0)
        elif op.startswith('sub') and re.match(r'sp, sp, #', rest):
            fr += int(rest.split('#')[1].split()[0], 0)
        elif op.startswith('ldr') and '[pc' in rest:
            m = re.search(r'\(([0-9a-f]+) <', rest)
            if m: lastldr[rest.split(',')[0].strip()] = int(m.group(1), 16)
        elif op.startswith('add') and re.match(r'sp, (r\d+)$', rest):
            r = re.match(r'sp, (r\d+)$', rest).group(1)
            v = words.get(lastldr.get(r, -1))
            if v is not None and v & 0x80000000: fr += (1 << 32) - v
            else: dynamic.add(n)
        elif op.startswith('mov') and rest.startswith('sp,'):
            dynamic.add(n)
        if op in ('bl', 'b', 'b.n', 'b.w', 'blx') or op.startswith('b') and len(op) <= 5 and op not in ('bx', 'bkpt', 'bics', 'bic'):
            m = re.search(r'<([^>+]+)>', rest)
            if m and m.group(1) != n and (op in ('bl', 'blx') or '+' not in rest.split('<')[1]):
                calls[n].add(m.group(1))
            elif op == 'blx' and re.match(r'r\d+$|ip$', rest.strip()):
                indirect[n] += 1
    if n.endswith('_veneer'):
        for a, op, rest in f['ins']:
            if op == '.word' and words.get(a) is not None:
                t = addr2name.get(words[a] & ~1)
                if t: calls[n].add(t)
    rom = 48 if indirect[n] and (n.startswith('__wrap_') or n.startswith('__aeabi') or n.startswith('rom_')) else 0
    frame[n] = fr + extra.get(n, rom)
for k, vs in edges_add.items():
    for v in vs: calls[k].add(v)

sys.setrecursionlimit(10000)
memo, onstack, cycles = {}, set(), set()
def depth(n):
    if n in memo: return memo[n]
    if n in onstack:
        cycles.add(n); return (0, [n + '(cycle)'])
    onstack.add(n)
    best = (0, [])
    for c in (() if n in cut else calls.get(n, ())):
        if c not in funcs and c not in frame: continue
        d = depth(c)
        if d[0] > best[0]: best = d
    onstack.discard(n)
    r = (frame.get(n, 0) + best[0], [n] + best[1])
    memo[n] = r
    return r

for r in roots:
    d, path = depth(r)
    print(f'{r}: {d} bytes')
    acc = 0
    for p in path:
        nm = p.replace('(cycle)', '')
        acc += frame.get(nm, 0)
        mark = ' INDIRECT' if indirect.get(nm) else ''
        print(f'   {frame.get(nm,0):5d} {acc:6d} {p}{mark}')
if cycles: print('cycles at:', ' '.join(sorted(cycles)[:30]))
if show:
    # indirect calls reachable from the roots
    seen = set(); st = list(roots)
    while st:
        n = st.pop()
        if n in seen: continue
        seen.add(n); st.extend(calls.get(n, ()))
    print('indirect calls reachable:')
    for n in sorted(seen):
        if indirect.get(n): print('  ', n, indirect[n])
    print('dynamic sp:', ' '.join(sorted(x for x in dynamic if x in seen)))

# --to TARGET: deepest stack at the entry of TARGET, from each root (no cycles)
if '--to' in sys.argv:
    tgt = sys.argv[sys.argv.index('--to') + 1]
    memo2 = {}
    def reach(n, stack):
        if n == tgt: return (0, [n])
        if n in memo2: return memo2[n]
        if n in stack: return None
        stack.add(n); best = None
        for c in (() if n in cut else calls.get(n, ())):
            r = reach(c, stack)
            if r is not None and (best is None or r[0] > best[0]): best = r
        stack.discard(n)
        res = None if best is None else (frame.get(n, 0) + best[0], [n] + best[1])
        memo2[n] = res
        return res
    for r in roots:
        x = reach(r, set())
        print(f'to {tgt} from {r}:', x[0] if x else None, ' > '.join(x[1]) if x else '')
