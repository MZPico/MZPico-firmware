#!/usr/bin/env python3
"""Worst-case stack depth over the call graph of a firmware ELF (Thumb-1, RP2040).

usage: stack_depth.py ELF MODEL.py [--detail N] [--only REGEX] [--unres]
                                   [--su DIR] [--sites REGEX] [--frames N]

  ELF      build/mzpico_<board>_<flash>[_w].elf
  MODEL    core1.py or core0.py: the paths to sum and the rules for the
           indirect calls (set STACK_NOERR=1 to leave the SD driver's
           error printf out)
  --detail N   also print the frames >= N bytes along each deepest path
  --only RX    only the paths whose label matches
  --unres      list reachable functions with indirect calls no rule covers
  --su DIR     cross-check the frames against GCC -fstack-usage files
               (mksu.py BUILD_DIR DIR makes them from compile_commands.json)
  --sites RX   show how the indirect call sites of matching functions were read
  --frames N   list all frames >= N bytes and exit

Method: arm-none-eabi-objdump -d. A function's frame is what its prologue
takes (push, sub sp, add sp with a negative literal); the call graph is the
bl / tail-b targets. Indirect calls: a `blx rN` whose register was loaded
through a vtable pointer is resolved from the vtables in the ELF (slot
offset x the class family the model names for the caller); function
pointers and what could not be traced are added by the model's rules. The
deepest path from a root is the sum of the frames along it.

Limits: a sum over the static graph, not a measurement - a path may be
impossible at run time (over-estimate), a missing rule hides a callee
(under-estimate; --unres lists the candidates), interrupt frames are not
added, and alloca/VLA frames are only flagged ([dyn]). Recursion: a path
never holds the same function twice, and the deepest such path is searched
exhaustively through the call cycles; where that search is too large
(--budget steps, the lwIP callback graph of core 0) the row is an upper
bound instead - every function of a cycle group counted once - and
marked. The on-card measurement is src/core_stack.c.
"""
import sys, re, subprocess, collections, os, glob

elf = sys.argv[1]
cfgfile = sys.argv[2]
args = sys.argv[3:]
def opt(name, default=None):
    if name in args:
        i = args.index(name)
        return args[i + 1]
    return default
DETAIL = opt('--detail')
ONLY = opt('--only')
SU = opt('--su')
BUDGET = int(opt('--budget', '400000'))
FRAMES = opt('--frames')
UNRES = '--unres' in args

dis = subprocess.run(['arm-none-eabi-objdump', '-d', '-j', '.text', '-j', '.data', elf],
                     capture_output=True, text=True).stdout
funcs = {}
cur = None
words = {}
hdr = re.compile(r'^([0-9a-f]{8}) <(.+)>:$')
ins = re.compile(r'^\s*([0-9a-f]+):\s+([0-9a-f ]+?)\s{2,}(\S+)\s*(.*)$')
for l in dis.split('\n'):
    m = hdr.match(l)
    if m:
        cur = m.group(2)
        funcs[cur] = {'addr': int(m.group(1), 16), 'ins': []}
        continue
    m = ins.match(l)
    if m and cur:
        addr = int(m.group(1), 16); op = m.group(3); a = m.group(4)
        funcs[cur]['ins'].append((addr, op, a))
        if op == '.word':
            words[addr] = int(a.split()[0], 16)

def frame(f):
    depth = 0; mx = 0; pro = None; lit = {}
    for addr, op, a in f['ins']:
        if op == 'push' or (op.startswith('stmdb') and a.startswith('sp!')):
            n = len(re.findall(r'r\d+|lr|ip|sl|fp|sb', a.split('{')[1])); depth += 4 * n
        elif op in ('sub', 'subs', 'sub.w') and re.match(r'sp, (sp, )?#(\d+)', a):
            depth += int(re.match(r'sp, (sp, )?#(\d+)', a).group(2))
        elif op == 'ldr' and '[pc' in a:
            m = re.search(r'\(([0-9a-f]+) <', a) or re.search(r'@ \(([0-9a-f]+)', a)
            if m: lit[a.split(',')[0]] = int(m.group(1), 16)
        elif op == 'add' and re.match(r'sp, (r\d+)$', a):
            r = re.match(r'sp, (r\d+)$', a).group(1)
            v = words.get(lit.get(r, -1))
            if v is not None and v & 0x80000000: depth += (1 << 32) - v
        elif op == 'mov' and a.startswith('sp,'):
            f['dyn'] = True
        if depth > mx: mx = depth
        if pro is None and (op.startswith('b') or op in ('pop',)): pro = depth
        if op == 'pop' or (op in ('add', 'adds') and a.startswith('sp, #')) or (op == 'add' and re.match(r'sp, r\d+$', a)):
            if pro is not None: depth = pro
    return mx

names = list(funcs)
dem = dict(zip(names, subprocess.run(['arm-none-eabi-c++filt'], input='\n'.join(names),
                                     capture_output=True, text=True).stdout.split('\n')))

def find(s, must=True):
    if s in funcs: return s
    c = [n for n in names if s in dem[n]]
    ex = [n for n in c if dem[n] == s or dem[n].split('(')[0] == s]
    if len(ex) == 1: return ex[0]
    if len(c) == 1: return c[0]
    if not must: return None
    raise SystemExit(f'symbol {s!r}: {len(c)} matches: {[dem[x] for x in c][:8]}')

def findall(rx):
    r = re.compile(rx)
    return [n for n in names if r.search(dem[n])]

calls = {}; indirect = {}; sites = {}
def regdef(insl, i, reg):
    # nearest preceding instruction (linear order) that writes reg
    for j in range(i - 1, max(-1, i - 40), -1):
        addr, op, a = insl[j]
        if op in ('ldr', 'ldr.w') and a.startswith(reg + ','):
            m = re.match(r'%s, \[(\w+)(?:, #(\d+))?\]' % reg, a)
            if m: return j, m.group(1), int(m.group(2) or 0)
            return j, None, None
        if re.match(r'(mov|movs|add|adds|sub|subs|pop|ldrb|ldrh|lsl|lsls|asr|asrs|lsrs|mvns|negs|eors|orrs|ands|bl|blx)\b', op):
            if op in ('bl', 'blx') and reg in ('r0', 'r1', 'r2', 'r3', 'ip'): return j, None, None
            if op == 'pop' and reg in a: return j, None, None
            if op not in ('bl', 'blx', 'pop') and a.startswith(reg + ','): return j, None, None
    return None, None, None
for n, f in funcs.items():
    cs = set(); ind = 0; st = []
    il = f['ins']
    for i, (addr, op, a) in enumerate(il):
        m = re.search(r'<([^>+]+)>$', a)
        if op in ('bl', 'blx') and m: cs.add(m.group(1))
        elif op in ('b.n', 'b.w', 'b') and m and m.group(1) != n: cs.add(m.group(1))
        elif op == 'blx' or (op == 'bx' and not a.startswith('lr')):
            ind += 1
            reg = a.strip()
            j, base, off = regdef(il, i, reg)
            kind = ('?', None)
            if base is not None:
                j2, base2, off2 = regdef(il, j, base)
                if base2 is not None and off2 == 0: kind = ('v', off)
                else: kind = ('f', off)
            st.append(kind)
    calls[n] = cs; indirect[n] = ind; sites[n] = st
    f['frame'] = frame(f)

# vtables from the ELF
import struct
def load_vtables():
    raw = open(elf, 'rb').read()
    shoff, = struct.unpack_from('<I', raw, 0x20); shentsize, shnum = struct.unpack_from('<HH', raw, 0x2E)
    secs = []
    for i in range(shnum):
        nm, ty, fl, ad, of, sz = struct.unpack_from('<IIIIII', raw, shoff + i * shentsize)
        if ty == 1: secs.append((ad, of, sz))
    def rd(addr):
        for ad, of, sz in secs:
            if ad <= addr < ad + sz: return struct.unpack_from('<I', raw, of + addr - ad)[0]
        return None
    a2f = {}
    for n, f in funcs.items(): a2f.setdefault(f['addr'], n)
    vt = {}
    out = subprocess.run(['arm-none-eabi-nm', '-S', elf], capture_output=True, text=True).stdout
    for l in out.split('\n'):
        p = l.split()
        if len(p) == 4 and p[3].startswith('_ZTV'):
            ad = int(p[0], 16); sz = int(p[1], 16)
            cls = subprocess.run(['arm-none-eabi-c++filt', p[3]], capture_output=True, text=True).stdout.strip().replace('vtable for ', '')
            slots = {}
            for o in range(8, sz, 4):
                w = rd(ad + o)
                if w is None: continue
                fn = a2f.get(w & ~1)
                if fn: slots[o - 8] = fn
            vt[cls] = slots
    return vt
VT = load_vtables()
for n in names:
    m = re.match(r'_+(.+)_veneer$', n)
    if m:
        t = m.group(1)
        for c in (t, '_' + t):
            if c in funcs: calls[n].add(c)

if FRAMES:
    for fr, n in sorted(((f['frame'], dem[n]) for n, f in funcs.items() if f['frame'] >= int(FRAMES)), reverse=True):
        print(fr, n[:120])
    sys.exit(0)

cfg = {'FUNCS': set(dem.values()), 'MODEL_FILE': cfgfile}
exec(open(cfgfile).read(), cfg)
modelled = set()
vres = collections.defaultdict(int)
for rx, fam in cfg.get('VFAM', []):
    r = re.compile(rx); fr = re.compile(fam)
    for n in names:
        if not indirect[n] or not r.search(dem[n]): continue
        for k, off in sites[n]:
            hit = False
            if k == 'v':
                for cls, slots in VT.items():
                    if fr.search(cls) and off in slots:
                        calls[n].add(slots[off]); hit = True
            elif k == '?' and cfg.get('VQ') and re.search(cfg['VQ'], dem[n]):
                # untraceable register: any non-destructor slot of the family
                for cls, slots in VT.items():
                    if fr.search(cls):
                        for o, t in slots.items():
                            if o >= 8: calls[n].add(t)
                hit = True
            if hit: vres[n] += 1
for n in names:
    if indirect[n] and vres[n] >= indirect[n]: modelled.add(n)
if '--sites' in args:
    r = re.compile(opt('--sites'))
    for n in names:
        if indirect[n] and r.search(dem[n]): print('SITES', dem[n][:70], sites[n], 'vres', vres[n])
for c, d in cfg.get('EDGES', []):
    cn = find(c, False); dn = find(d, False)
    if cn and dn: calls[cn].add(dn); modelled.add(cn)
    elif not cfg.get('LENIENT'): print(f'# edge skipped (missing): {c} -> {d}', file=sys.stderr)
for rx, targets in cfg.get('IND', []):
    r = re.compile(rx)
    ts = []
    for t in targets:
        got = findall(t)
        if not got and not cfg.get('LENIENT'): print(f'# IND target missing: {t}', file=sys.stderr)
        ts += got
    for n in names:
        if indirect[n] and r.search(dem[n]):
            calls[n].update(ts); modelled.add(n)
for rx in cfg.get('LEAF_IND', []):   # indirect calls known not to matter
    r = re.compile(rx)
    for n in names:
        if indirect[n] and r.search(dem[n]): modelled.add(n)
IGN = [re.compile(x) for x in cfg.get('IGNORE_RE', [])]
ign_global = {n for n in names if any(r.search(dem[n]) for r in IGN)}

sys.setrecursionlimit(20000)

def analyse(chain, ignore=(), cut=(), stop=()):
    ign = set(ign_global)
    for x in ignore:
        ign.update(findall(x))
    cuts = set()
    for c, d in cut:
        for cn in findall(c):
            for dn in findall(d): cuts.add((cn, dn))
    stops = set()
    for x in stop: stops.update(findall(x))
    def succ(n):
        if n in stops or n not in funcs: return []
        return [c for c in sorted(calls[n]) if c in funcs and c not in ign and (n, c) not in cuts]

    # Longest path on which no function appears twice (recursion is cut at
    # the first repeat). A depth found below a cut is only valid for the
    # call stack it was found under: `low` is the shallowest stack position
    # of a function that a cut below n ran into, and the depth is cached only
    # when that is not above n - i.e. when no ancestor shaped it. Inside a
    # strongly connected component this is an exhaustive search (the problem
    # is NP-hard); past BUDGET steps the search stops and the caller falls
    # back to bound(), an upper bound.
    memo = {}; pos = {}; cycles = set(); steps = [0]
    class Budget(Exception): pass
    def depth(n):
        # a cached depth is the best with nothing above it; it also holds
        # here unless its path runs through a function that is on the stack
        if n in memo and not any(x in pos for x in memo[n][1]):
            return memo[n] + (len(pos) + 1,)
        steps[0] += 1
        if steps[0] > BUDGET: raise Budget()
        pos[n] = len(pos)
        best = (0, []); low = len(pos) + 1
        for c in succ(n):
            if c in pos:                      # recursion: cut here
                cycles.add(c); low = min(low, pos[c]); continue
            d, p, l = depth(c)
            low = min(low, l)
            if d > best[0]: best = (d, p)
        del pos[n]
        r = (funcs[n]['frame'] + best[0], [n] + best[1])
        if low >= len(pos) and n not in memo: memo[n] = r   # nothing above n was involved
        return r + (low,)

    # Upper bound for when the search is too large: every function of a
    # strongly connected component at most once (the sum of its frames),
    # then the deepest way out of it.
    def bound(root):
        index = {}; lowl = {}; st = []; on = set(); comp = {}; comps = []
        def strong(v):                         # Tarjan, iterative
            work = [(v, iter(succ(v)))]
            index[v] = lowl[v] = len(index); st.append(v); on.add(v)
            while work:
                u, it = work[-1]
                for w in it:
                    if w not in index:
                        index[w] = lowl[w] = len(index); st.append(w); on.add(w)
                        work.append((w, iter(succ(w)))); break
                    elif w in on: lowl[u] = min(lowl[u], index[w])
                else:
                    work.pop()
                    if work: lowl[work[-1][0]] = min(lowl[work[-1][0]], lowl[u])
                    if lowl[u] == index[u]:
                        c = []
                        while True:
                            w = st.pop(); on.discard(w); comp[w] = len(comps); c.append(w)
                            if w == u: break
                        comps.append(c)
        strong(root)
        val = {}
        for ci, c in enumerate(comps):         # Tarjan emits callees' components first
            out = 0
            for u in c:
                for w in succ(u):
                    if comp[w] != ci: out = max(out, val[comp[w]])
            val[ci] = sum(funcs[u]['frame'] for u in c) + out
            if len(c) > 1: cycles.update(c)
        return val[comp[root]]
    ch = [find(x) for x in chain.split('>')]
    found = None
    try:
        tot, path, _ = depth(ch[-1])
    except Budget:
        # too large: an upper bound, and one deep path actually found (the
        # search cut wherever a cached path would repeat a function: a lower
        # bound of the model's)
        pos.clear()
        gm = {}; gs = set()
        def greedy(n):
            if n in gs or (n in gm and any(x in gs for x in gm[n][1])): return (0, [])
            if n in gm: return gm[n]
            gs.add(n); best = (0, [])
            for c in succ(n):
                d = greedy(c)
                if d[0] > best[0]: best = d
            gs.discard(n)
            gm[n] = (funcs[n]['frame'] + best[0], [n] + best[1])
            return gm[n]
        lo, path = greedy(ch[-1])
        pre = sum(funcs[x]['frame'] for x in ch[:-1])
        found = lo + pre
        tot = bound(ch[-1])
    tot += sum(funcs[x]['frame'] for x in ch[:-1])
    path = ch[:-1] + path
    seen = set()
    def reach(n):
        if n in seen or n not in funcs: return
        seen.add(n)
        if n in stops: return
        for c in calls[n]:
            if c not in ign and (n, c) not in cuts: reach(c)
    reach(ch[-1])
    unres = sorted(dem[n][:90] for n in seen if indirect[n] and n not in modelled)
    return tot, path, cycles, unres, found

if SU:
    def key(sig):
        sig = re.sub(r'\s*\[clone[^\]]*\]', '', sig)
        sig = re.sub(r'<[^<>]*>', '', sig)   # template arguments
        sig = re.sub(r'<[^<>]*>', '', sig)
        head = sig.split('(')[0].strip()
        return head.split(' ')[-1] if head else sig
    su = {}
    for fn in glob.glob(os.path.join(SU, '**', '*.su'), recursive=True):
        for l in open(fn):
            p = l.rstrip('\n').split('\t')
            if len(p) >= 3:
                name = p[0].split(':', 3)[-1]
                su.setdefault(key(name), set()).add(int(p[1]))
    bad = 0; ok = 0; none = 0
    for n in names:
        d = dem[n]
        cands = su.get(key(d))
        if not cands: none += 1; continue
        if funcs[n]['frame'] in cands: ok += 1
        else:
            bad += 1
            if funcs[n]['frame'] >= 64 or max(cands) >= 64:
                print(f'SU MISMATCH tool {funcs[n]["frame"]} vs su {sorted(cands)}  {d[:100]}')
    print(f'# su check: {ok} match, {bad} differ, {none} functions without su data (libc, SDK, clones)')

allunres = collections.Counter()
for item in cfg['PATHS']:
    label, chain = item[0], item[1]
    kw = item[2] if len(item) > 2 else {}
    if ONLY and not re.search(ONLY, label): continue
    try:
        tot, path, cycles, unres, found = analyse(chain, **kw)
    except SystemExit as e:
        print(f'     -  {label}   ({str(e)[:60]})'); continue
    print(f'{tot:6d}  {label}' + ('' if found is None else f'   [upper bound: the search through its call cycles is too large; a path of {found} was found]'))
    if DETAIL is not None:
        acc = 0
        for n in path:
            acc += funcs[n]['frame']
            if funcs[n]['frame'] >= int(DETAIL):
                print(f"          {funcs[n]['frame']:5d} {acc:5d}  {dem[n][:100]}"
                      f"{' [ind]' if indirect[n] and n not in modelled else ''}{' [dyn]' if funcs[n].get('dyn') else ''}")
        if cycles: print('          cycles:', sorted(dem[c][:50] for c in cycles)[:12])
    for u in unres: allunres[u] += 1
if UNRES:
    print('# reachable functions with unmodelled indirect calls:')
    for u, c in sorted(allunres.items()): print(f'#   {c:3d}  {u}')
