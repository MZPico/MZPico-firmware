#!/bin/sh
# Host test of src/inflate.c against zlib (python3): the firmware's own
# embedded images when a build directory is given, and made-up data that
# reaches stored blocks, the fixed code, long runs and the full window.
set -e
cd "$(dirname "$0")"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
python3 - "$T" "$@" <<'PY'
import sys, zlib, os, random, glob
t = sys.argv[1]
def pack(d, level=9):
    # level as (level, strategy): the fixed code with matches, runs only, no matches
    level, strat = level if isinstance(level, tuple) else (level, zlib.Z_DEFAULT_STRATEGY)
    c = zlib.compressobj(level, zlib.DEFLATED, -12, 8, strat)
    return c.compress(d) + c.flush()
random.seed(7)
src = open('../../src/inflate.c', 'rb').read()
cases = {
    'empty': (b'', 9), 'one': (b'A', 9), 'text': (src, 9), 'text1': (src, 1),
    'stored': (random.randbytes(70000), 0), 'random': (random.randbytes(50000), 9),
    'zeros': (bytes(200000), 9), 'run': (b'ab' * 40000, 9),
    'far': (b''.join(random.randbytes(4000) + bytes([i % 256]) * 90 for i in range(20)) * 3, 9),
    'mixed': (src * 3 + random.randbytes(9000) + bytes(5000) + src[::-1], 6),
    'fixed': (src * 2, (9, zlib.Z_FIXED)), 'rle': (src + bytes(3000) + b'x' * 900, (9, zlib.Z_RLE)),
    'huff': (src, (9, zlib.Z_HUFFMAN_ONLY)), 'filtered': (src[::-1] + src, (5, zlib.Z_FILTERED)),
}
for d in sys.argv[2:]:
    for f in glob.glob(os.path.join(d, '**', '*.mzf'), recursive=True):
        cases['mzf_' + os.path.basename(f)] = (open(f, 'rb').read(), 9)
for n, (d, lv) in cases.items():
    open(f'{t}/{n}.z', 'wb').write(pack(d, lv)); open(f'{t}/{n}.bin', 'wb').write(d)
open(f'{t}/list', 'w').write(' '.join(f'{t}/{n}.z {t}/{n}.bin' for n in cases))
PY
${CC:-cc} -O1 -g -fsanitize=address,undefined -Wall -Wextra -I../../src -o "$T/t" test.c ../../src/inflate.c
"$T/t" $(cat "$T/list")
