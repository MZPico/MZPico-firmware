#!/usr/bin/env python3
"""Embedded image -> C++ header.

Input: an .mzf file, or a header holding one `uint8_t name[] = {0x..}` array
(src/mzf_basic.hpp). Output `emb_<name>.hpp` defines

    emb_<name>_size     bytes of the image as it is served
    emb_<name>_packed   true: _data is raw deflate (window 4 KB), unpacked
                        by src/inflate.c while it is served (#73)
    emb_<name>_data[]   what is kept in flash

The window size is INFLATE_WIN_BITS of src/inflate.h.
"""
import argparse
import re
import sys
import zlib
from pathlib import Path

WIN_BITS = 12


def read_image(path: Path) -> bytearray:
    if path.suffix in ('.hpp', '.h'):
        # exactly one `uint8_t name[N] = { 0x.., ... };` of two-digit bytes
        m = re.search(r'uint8_t\s+\w+\[(\d*)\]\s*=\s*\{([^{}]*)\}', path.read_text())
        if not m:
            sys.exit(f'{path}: no uint8_t array found')
        tokens = [t.strip() for t in m.group(2).split(',') if t.strip()]
        if not all(re.fullmatch(r'0x[0-9A-Fa-f]{2}', t) for t in tokens):
            sys.exit(f'{path}: the array is not made of 0xNN bytes only')
        if m.group(1) and int(m.group(1)) != len(tokens):
            sys.exit(f'{path}: {len(tokens)} bytes in an array declared [{m.group(1)}]')
        dt = bytes(int(t, 16) for t in tokens)
    else:
        dt = path.read_bytes()
    # Strip trailing zeros; the header's size field (bytes 18, 19) follows
    data = bytearray(dt.rstrip(b'\x00'))
    if len(data) < 128:
        sys.exit(f'{path}: {len(data)} bytes is not an MZF image (128-byte header)')
    size = len(data) - 128
    data[18] = size & 0xFF
    data[19] = (size >> 8) & 0xFF
    return data


def pack(data: bytes) -> bytes:
    c = zlib.compressobj(9, zlib.DEFLATED, -WIN_BITS)
    z = c.compress(data) + c.flush()
    d = zlib.decompressobj(-WIN_BITS)
    if d.decompress(z) + d.flush() != data:
        sys.exit('pack: the packed image does not unpack to itself')
    return z


def header(src: Path, name: str, data: bytes, packed: bool) -> str:
    stored = pack(data) if packed else bytes(data)
    out = ['#pragma once', '#include <cstdint>', f'// Generated from: {src.name}',
           f'// {len(data)} bytes' + (f', kept packed in {len(stored)}' if packed else ''), '',
           f'inline constexpr uint32_t {name}_size = {len(data)};',
           f'inline constexpr bool {name}_packed = {"true" if packed else "false"};',
           # inline (C++17): ONE definition program-wide. A plain namespace-scope
           # const has internal linkage: every including file got its own copy
           f'inline constexpr uint8_t {name}_data[{len(stored)}] = {{']
    for i in range(0, len(stored), 16):
        out.append('    ' + ', '.join(f'0x{b:02X}' for b in stored[i:i + 16]) + ',')
    out.append('};')
    return '\n'.join(out) + '\n'


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('input')
    ap.add_argument('output_h', help='emb_<name>.hpp')
    ap.add_argument('--pack', action='store_true')
    a = ap.parse_args()
    src, dst = Path(a.input), Path(a.output_h)
    if not src.exists():
        sys.exit(f'Error: input file not found: {src}')
    dst.write_text(header(src, dst.stem, read_image(src), a.pack))
    print(f'Header generated: {dst}')


if __name__ == '__main__':
    main()
