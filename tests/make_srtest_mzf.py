#!/usr/bin/env python3
"""Assemble the read-only SRAM card check (issue #49) and wrap it as an MZF.

The monitor's ES fills the SRAM card from a tape; this program makes the
same writes without one. It prints the card's first nine bytes (the header
the ROM checks), writes a header and three bytes of a body as ES does - a
read-only card must ignore them - and prints the nine bytes again:

    two equal lines   the refused write left no trace (expected)
    2nd line 55 ...   the first written byte is read back: the EB after it
                      fails with a checksum error (v0.7.0 and older)

Only for the default, read-only card: with [sramdisk] in_ram=true and
read_only=false the writes go in, both lines differ and the boot menu is
gone until the next power-on. It ends in an endless loop: press RESET.

Opcodes used (standard Z80 encodings):
  IN A,(n)     DB n        reset strobe 0xF8, data 0xF9
  OUT (n),A    D3 n        data 0xFA
  LD A,n       3E n
  LD B,n       06 n
  DJNZ e       10 e
  PUSH/POP BC  C5 / C1
  CALL nn      CD lo hi    0x03C3 prints A as hex, 0x0006 a new line
  JR e         18 e
"""
import os

RESET, READ, WRITE = 0xF8, 0xF9, 0xFA
PRTA, NEWLINE = 0x03C3, 0x0006
ORG = 0x1200


def call(a):
    return [0xCD, a & 0xFF, a >> 8]


show = [0xDB, RESET, 0x06, 9]                      # IN A,(F8) ; LD B,9
loop = [0xC5, 0xDB, READ] + call(PRTA) + [0xC1]    # PUSH BC ; IN A,(F9) ; print ; POP BC
show += loop + [0x10, 0x100 - len(loop) - 2] + call(NEWLINE)
save = [0xDB, RESET, 0x06, 12, 0x3E, 0x55,         # IN A,(F8) ; LD B,12 ; LD A,55
        0xD3, WRITE, 0x10, 0xFC]                   # OUT (FA),A ; DJNZ -4
body = bytes(show + save + show + [0x18, 0xFE])

header = bytearray(128)
header[0] = 0x01                          # attribute: machine code (OBJ)
name = b"SRTEST"
header[1:1 + len(name)] = name
for i in range(1 + len(name), 0x12):      # name field padded with 0x0D
    header[i] = 0x0D
header[0x12:0x14] = len(body).to_bytes(2, "little")
header[0x14:0x16] = ORG.to_bytes(2, "little")
header[0x16:0x18] = ORG.to_bytes(2, "little")

if __name__ == "__main__":
    out_path = os.path.join(os.path.dirname(os.path.abspath(__file__)), os.pardir, "srtest.mzf")
    with open(out_path, "wb") as f:
        f.write(bytes(header) + body)
    print(f"wrote {out_path}: {len(body)} bytes of code, load/exec 0x{ORG:04X}")
    print(body.hex(" "))
