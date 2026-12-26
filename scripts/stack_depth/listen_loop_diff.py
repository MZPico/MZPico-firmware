#!/usr/bin/env python3
"""Is the bus hot path the same machine code as in a reference build?

usage: listen_loop_diff.py REFERENCE.elf NEW.elf [--show]

Compares listen_loop, restart_bus_sms, reset_handler and the multi-listener
dispatch (MZDeviceManager::handleRead/handleWrite) instruction by
instruction. Two builds never have the same addresses, so exactly one thing
is normalised: an absolute address of the image is replaced by what it
points at, tagged with the memory it is in (`ram:` / `flash:`), because a
function or table that moved from RAM to flash is an XIP stall on this path.

  - branch and call targets keep their symbolic form: `b.n ram:<listen_loop+0x4c>`
    and `b.n ram:<listen_loop+0x50>` differ; `bl ram:<a>` and `bl ram:<b>` differ, and
    so do `bl ram:<a>` and `bl flash:<a>`;
  - pc-relative literal loads keep their offset (`ldr r3, [pc, #472]`) and
    the pool slot they read (`<listen_loop+0x1f8>`);
  - a literal-pool word that is an address inside the image (flash or RAM)
    becomes `&ram:symbol+offset`, looked up in that ELF's own symbol table - so
    a literal that points at another object, or at another offset in it,
    differs; one that points at nothing known is reported and counts as a
    difference;
  - every other literal (peripheral addresses, masks, constants) and every
    immediate is compared as it is.

Only these five functions are compared, not what they call.

Exit status 0 only if all five functions are identical. --show prints the
normalised listing of the new ELF's listen_loop (to see what is compared).
"""
import re, subprocess, sys

FUNCS = ['_ZL11listen_loopv', '_ZL15restart_bus_smsv', '_ZL13reset_handlerv',
         '_ZN15MZDeviceManager10handleReadEhPhh', '_ZN15MZDeviceManager11handleWriteEhhh']
# what counts as "an address inside the image": XIP flash and RAM + scratch banks
REGIONS = [(0x10000000, 0x11000000, 'flash:'), (0x20000000, 0x20042000, 'ram:')]


def region(v):
    return next((n for lo, hi, n in REGIONS if lo <= v < hi), None)


def symbols(elf):
    out = subprocess.run(['arm-none-eabi-nm', '-S', '-n', elf], capture_output=True, text=True, check=True).stdout
    syms = []
    for l in out.split('\n'):
        p = l.split()
        if len(p) == 4 and p[2] not in 'aAU' and not p[3].startswith('$'):
            syms.append((int(p[0], 16) & ~1 if p[2] in 'tTwW' else int(p[0], 16), int(p[1], 16), p[3]))
    return sorted(syms)


def resolve(syms, v):
    """address -> 'name+0xoff' of the sized symbol that contains it (smallest name on a tie)"""
    best = None
    for cand in (v, v & ~1):
        for a, s, n in syms:
            if a <= cand < a + max(s, 1):
                key = (cand - a, n)
                if best is None or key < best: best = key
        if best: break
    return None if best is None else (f'{best[1]}+0x{best[0]:x}' if best[0] else best[1])


def listing(elf, fn, syms):
    dis = subprocess.run(['arm-none-eabi-objdump', '-d', '-z', '--no-show-raw-insn', '--disassemble=' + fn, elf],
                         capture_output=True, text=True, check=True).stdout
    out = []; unresolved = 0; on = False
    for l in dis.split('\n'):
        m = re.match(r'^([0-9a-f]+) <.*>:$', l)
        if m: on = True; out.append(f'placed in {region(int(m.group(1), 16))}'); continue
        m = re.match(r'^\s*[0-9a-f]+:\s+(\S+)\s*(.*?)\s*$', l)
        if not on or not m: continue
        op, a = m.group(1), m.group(2)
        if op == '.word':
            v = int(a.split()[0], 16)
            if region(v):
                r = resolve(syms, v)
                if r is None: unresolved += 1; r = '?unresolved'
                a = '&' + region(v) + r
            else:
                a = f'0x{v:08x}'
        else:
            # "20002a10 <sym+0xc0>" -> "<sym+0xc0>" (branch / call targets, literal pool slots)
            a = re.sub(r'\b([0-9a-f]{8}) (<[^>]+>)', lambda m: (region(int(m.group(1), 16)) or '?:') + m.group(2), a)
            a = re.sub(r'\s*@ 0x[0-9a-f]+$', '', a)          # objdump's hex echo of an immediate
        out.append(f'{op} {a}'.rstrip())
    return out, unresolved


def main():
    args = [x for x in sys.argv[1:] if not x.startswith('--')]
    if len(args) != 2: sys.exit(__doc__)
    ref, new = args
    sr, sn = symbols(ref), symbols(new)
    rc = 0
    for fn in FUNCS:
        a, ua = listing(ref, fn, sr); b, ub = listing(new, fn, sn)
        if not a or not b:
            print(f'{fn}: MISSING (reference {len(a)} lines, new {len(b)})'); rc = 1; continue
        nw = sum(x.startswith('.word') for x in b); ni = len(b) - nw - 1   # - the 'placed in' line
        if a == b and not ua and not ub:
            print(f'{fn}: identical ({ni} instructions, {nw} literals)')
        else:
            rc = 1
            print(f'{fn}: DIFFERENT ({len(a)} vs {len(b)} lines; unresolved literals {ua}/{ub})')
            import difflib
            for d in list(difflib.unified_diff(a, b, 'reference', 'new', lineterm='', n=1))[:40]: print('   ' + d)
    if '--show' in sys.argv:
        print('\n'.join(listing(new, FUNCS[0], sn)[0]))
    sys.exit(rc)


main()
