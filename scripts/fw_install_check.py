#!/usr/bin/env python3
"""Does the firmware installer stay out of the flash it is erasing?

usage: fw_install_check.py FIRMWARE.elf [PATH/TO/arm-none-eabi-objdump]

Walks everything install_and_reboot (src/fw_update.cpp) can reach in the
image: every branch and call, and every address in the literal pools. All of
it has to be in RAM or in the boot ROM. A literal that points into flash is an
error too - a constant, a jump table or a function called through a register -
except the ones listed in ALLOWED. Exit status 0 = clean. Every build of the
firmware runs it (CMakeLists.txt): another compiler may inline, outline or
place things differently.
"""
import re, subprocess, sys

START = 'install_and_reboot'
FLASH = (0x10000000, 0x11000000)
RAM = (0x20000000, 0x20042000)
# (function, what it points at): why that is all right
ALLOWED = {
    'flash_init_boot2_copyout',   # SDK: copies the second stage to RAM once, before the first erase
    'fwup_hw_flash',              # the flash as data: what was just written
}
# never return, and are reached only by a failed argument check of the SDK
DEAD_ENDS = {'panic', 'hard_assertion_failure', 'panic_unsupported', '__assert_func'}


def run(*a):
    return subprocess.run(a, capture_output=True, text=True, check=True).stdout


def main(elf, objdump='arm-none-eabi-objdump'):
    tool = lambda name: objdump[:-len('objdump')] + name
    syms, by_name = {}, {}
    for l in run(tool('nm'), '-n', '-C', elf).split('\n'):
        p = l.split(None, 2)
        if len(p) == 3 and p[1] in 'tTwWdDrRbB' and not p[2].startswith('$'):
            a = int(p[0], 16)
            name = re.sub(r'\(.*', '', p[2])
            syms.setdefault(a, name)
            by_name.setdefault(name, a)
    # what is a function (a literal may also be the odd address of a variable)
    funcs = {int(p[1], 16) & ~1 for l in run(tool('readelf'), '-sW', elf).split('\n')
             if len(p := l.split()) >= 8 and p[3] == 'FUNC'}
    code, cur = {}, None
    # -D: the RAM functions are in .data
    for l in run(objdump, '-D', '-z', '-C', '-j', '.data', '-j', '.text', elf).split('\n'):
        m = re.match(r'^([0-9a-f]{8}) <(.*)>:$', l)
        if m:
            cur = int(m[1], 16)
            code[cur] = []
        elif cur is not None and re.match(r'^\s*[0-9a-f]+:\t', l):
            code[cur].append(l.split('\t'))
    import bisect
    start = by_name.get(START)
    if start is None:
        sys.exit(f'{START} is not in {elf}')
    inside = lambda r, v: r[0] <= v < r[1]
    # the function an address is in (a branch may go to the middle of one)
    starts = sorted(code)
    def home(v):
        i = bisect.bisect_right(starts, v & ~1) - 1
        return starts[i] if i >= 0 else None
    todo, seen, bad = [start], set(), []
    while todo:
        f = todo.pop()
        if f in seen: continue
        seen.add(f)
        name = syms.get(f, hex(f))
        if not inside(RAM, f):
            bad.append(f'{name} at {f:#x} is not in RAM')
            continue
        for ins in code[f]:
            op = ins[2].strip() if len(ins) > 2 else ''
            arg = ins[3] if len(ins) > 3 else ''
            if re.fullmatch(r'[0-9a-f]{8}', ins[1].strip()):   # a literal (an instruction shows as halfwords)
                v = int(ins[1], 16)
                if inside(FLASH, v):
                    to = syms.get(v & ~1, '')
                    if name in ALLOWED or to in DEAD_ENDS: continue
                    bad.append(f'{name} points at {v:#x} {to} in flash')
                elif inside(RAM, v) and v & 1 and (v & ~1) in funcs:
                    todo.append(v & ~1)              # a function through a register, or a veneer
            elif re.match(r'^(b|bl|blx|b[a-z]{2})(\.[nw])?$', op) and (m := re.match(r'^([0-9a-f]+) <', arg)):
                t = home(int(m[1], 16))
                if inside(FLASH, int(m[1], 16)): bad.append(f'{name} calls {syms.get(t, "?")} in flash')
                elif t is not None: todo.append(t)
    names = sorted(syms.get(f, hex(f)) for f in seen)
    print(f'{len(seen)} functions: ' + ', '.join(names))
    for b in bad: print('BAD: ' + b)
    if len(seen) < 8: bad.append('?'); print('BAD: too few functions found, the walk is broken')
    return 1 if bad else 0


if __name__ == '__main__':
    if len(sys.argv) not in (2, 3): sys.exit(__doc__)
    sys.exit(main(*sys.argv[1:]))
