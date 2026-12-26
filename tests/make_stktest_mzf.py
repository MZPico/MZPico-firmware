#!/usr/bin/env python3
"""Assemble the core-stack high-water mark reader and wrap it as an MZF file.

The program asks the card for CARDINFO (unicard command 0x9D, see
src/card_info.hpp), skips to the last two bytes of the 64-byte record and
prints them as four hex digits with the monitor's hex routine (0x03C3):

    first pair   core 1 stack (bus handlers, storage): the deepest it has
                 been SINCE THE BUS IS SERVED. Boot (ini, device creation,
                 mounts named in the ini) is not in it: the stack is painted
                 afresh when boot is over, and boot goes deeper (~1.9 KB)
                 than most handlers. Boot's own depth is in /api/heap only.
    second pair  core 0 stack (WiFi, audio): the deepest it has been since
                 the card started.

Each is in units of 16 bytes of the 4096-byte stack: 7C = 0x7C * 16 = 1984
bytes. FF = the canary at the low end of the stack was overwritten - the
stack overflowed (for core 1 also when that happened during boot); 00 =
firmware without the measurement (v0.7.0 and older).

It works on every board, no WiFi needed. Run it AFTER the operations whose
depth is wanted (folder mounts, saves into a mounted folder, Settings
changes...): the marks only ever grow until the card restarts.

The unicard ports are the default 0x50/0x51; for a [pico_mgr] with another
base_port run this script with the base port as its argument (e.g. 0x40).

Opcodes used (standard Z80 encodings):
  LD A,n       3E n
  OUT (n),A    D3 n
  LD B,n       06 n
  IN A,(n)     DB n
  DJNZ e       10 e
  CALL nn      CD lo hi
  JR e         18 e
"""
import sys

BASE = int(sys.argv[1], 0) if len(sys.argv) > 1 else 0x50
UC_CMD = BASE
UC_DATA = BASE + 1
CMD_CARDINFO = 0x9D
RECORD = 64
PRTA = 0x03C3
ORG = 0x1200

code = bytearray()
code.extend([0x3E, CMD_CARDINFO])   # LD A,0x9D
code.extend([0xD3, UC_CMD])         # OUT (cmd),A  the record is ready when this returns (/WAIT)
code.extend([0x06, RECORD - 2])     # LD B,62
code.extend([0xDB, UC_DATA])        # IN A,(data)  skip bytes 0..61
code.extend([0x10, 0xFC])           # DJNZ -4
code.extend([0xDB, UC_DATA])        # IN A,(data)  byte 62: core 1
code.extend([0xCD, PRTA & 0xFF, PRTA >> 8])
code.extend([0xDB, UC_DATA])        # IN A,(data)  byte 63: core 0
code.extend([0xCD, PRTA & 0xFF, PRTA >> 8])
code.extend([0x18, 0xFE])           # JR $

body = bytes(code)

# ---- MZF header: 128 bytes ----
header = bytearray(128)
header[0] = 0x01                          # attribute: machine code (OBJ)
name = b"STKTEST"
header[1:1 + len(name)] = name
for i in range(1 + len(name), 0x12):      # name field padded with 0x0D
    header[i] = 0x0D
header[0x12:0x14] = len(body).to_bytes(2, "little")   # file size
header[0x14:0x16] = ORG.to_bytes(2, "little")         # load address
header[0x16:0x18] = ORG.to_bytes(2, "little")         # exec address

import os
out_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir, "stktest.mzf")
with open(out_path, "wb") as f:
    f.write(bytes(header) + body)

print(f"wrote {out_path}: {len(body)} bytes of code, load/exec 0x{ORG:04X}")
print(body.hex(" "))
