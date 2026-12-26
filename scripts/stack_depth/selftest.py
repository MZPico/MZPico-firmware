#!/usr/bin/env python3
"""The depth search of stack_depth.py on small hand-made graphs (no ELF needed)."""
import random, sys, os
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'stack_depth.py')).read()
body = src[src.index('    def succ(n):'):src.index("    ch = [find(x) for x in chain.split('>')]")]
def run(frames, edges, root, budget=400000):
    ns = {'funcs': {n: {'frame': f} for n, f in frames.items()}, 'calls': {n: set(edges.get(n, [])) for n in frames},
          'stops': set(), 'ign': set(), 'cuts': set(), 'BUDGET': budget}
    code = 'def go(root):\n' + body + '''
    try:
        return depth(root)[0], bound(root)
    except Budget:
        return None, bound(root)
'''
    exec(code, ns)
    return ns['go'](root)
fails = 0
def check(name, got, want):
    global fails
    ok = got == want
    fails += not ok
    print(('ok   ' if ok else 'FAIL ') + f'{name}: {got}' + ('' if ok else f', expected {want}'))
# the case from the review of PR 51: a depth cached below a cut must not be reused out of its context
check('R>B>A>H beats R>A>H', run({'R': 8, 'A': 8, 'B': 8, 'H': 128}, {'R': ['A', 'B'], 'A': ['B', 'H'], 'B': ['A']}, 'R'), (152, 152))
check('no cycle', run({'R': 8, 'A': 16, 'B': 32, 'C': 64}, {'R': ['A', 'B'], 'A': ['C'], 'B': ['C']}, 'R'), (104, 104))
check('self recursion counted once', run({'R': 8, 'Q': 40, 'L': 4}, {'R': ['Q'], 'Q': ['Q', 'L']}, 'R'), (52, 52))
check('ring entered at two points', run({'R': 1, 'A': 10, 'B': 20, 'C': 40, 'X': 100}, {'R': ['A', 'C'], 'A': ['B'], 'B': ['C'], 'C': ['A', 'X']}, 'R')[0], 171)
check('upper bound >= exact on the ring', run({'R': 1, 'A': 10, 'B': 20, 'C': 40, 'X': 100}, {'R': ['A', 'C'], 'A': ['B'], 'B': ['C'], 'C': ['A', 'X']}, 'R')[1], 171)
check('budget exhausted -> bound only', run({'R': 8, 'A': 8, 'B': 8, 'H': 128}, {'R': ['A', 'B'], 'A': ['B', 'H'], 'B': ['A']}, 'R', budget=2), (None, 152))
# random graphs against plain enumeration of every path without a repeat
random.seed(1); wrong = 0
for _ in range(2000):
    N = 'ABCDEFGH'[:random.randint(2, 8)]; p = random.uniform(.1, .6)
    F = {n: random.choice([0, 8, 16, 40, 128]) for n in N}
    E = {n: [m for m in N if random.random() < p] for n in N}
    def every(n, seen): return F[n] + max([every(m, seen | {m}) for m in E[n] if m not in seen], default=0)
    want = every('A', {'A'}); exact, bound = run(F, E, 'A')
    wrong += exact != want or bound < want
check('2000 random graphs, wrong results', wrong, 0)
sys.exit(1 if fails else 0)
