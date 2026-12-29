#!/usr/bin/env python3
"""Assemble a RAM retention test and wrap it as an MZF file (memtest.mzf).

For the web-job spike (issue #87): the card holds the Z80 by /WAIT at
moments the program did not choose, and while it is held the dynamic RAM is
not refreshed. This program does no I/O at all - only a stolen slice can
stop it - and notices every byte of RAM that lost its content.

It fills 0x2000-0xCFFF (44 KB) with a pattern (low address byte XOR high
address byte), then checks it in an endless loop; every pass writes the
COMPLEMENT of what it found, so each cell is tested holding a 1 and holding
a 0 in turn (a cell decays toward one level only). After every pass (about
0.7 s) it prints the number of wrong bytes found since the start as four
hex digits and a space, with the monitor's routines.

    0000 0000 0000 ...   the RAM keeps its content
    anything else        it did not (or the bus was disturbed)

Not covered: RAM below 0x2000 and from 0xD000 up (about 30 %), so the
weakest cell of the machine may be outside. Take a margin of 2-4 on the
first length that fails.

Run it, then start stolen slices from a browser:
    http://<card>:8080/api/spike?way=d&op=spin&us=5000&n=200&gap=50

Opcodes (standard Z80): LD DE,nn 11; LD HL,nn 21; LD A,L 7D; XOR H AC; XOR C A9; CPL 2F; LD C,n 0E; LD A,C 79; LD C,A 4F;
PUSH BC C5; POP BC C1;
LD (HL),A 77; INC HL 23; LD A,H 7C; CP n FE; JR NZ,e 20; CP (HL) BE;
JR Z,e 28; INC DE 13; PUSH DE D5; POP DE D1; LD A,D 7A; LD A,E 7B;
CALL nn CD; JR e 18.
"""
import sys

ORG = 0x1200
START, END_HI = 0x2000, 0xD0
PRTHX = 0x03C3      # monitor: A as two hex digits
PRNTS = 0x000C      # monitor: a space

code = bytearray()
labels = {}
fix = []            # (position of the offset byte, label)

def lab(n): labels[n] = len(code)
def jr(op, n): code.extend([op, 0]); fix.append((len(code) - 1, n))
def call(a): code.extend([0xCD, a & 0xFF, a >> 8])

code.extend([0x11, 0x00, 0x00])                 # LD DE,0        wrong bytes so far
code.extend([0x0E, 0x00])                       # LD C,0         0x00 / 0xFF: this pass's polarity
code.extend([0x21, START & 0xFF, START >> 8])   # LD HL,START
lab('fill')
code.extend([0x7D, 0xAC, 0x77, 0x23])           # LD A,L / XOR H / LD (HL),A / INC HL
code.extend([0x7C, 0xFE, END_HI])               # LD A,H / CP END_HI
jr(0x20, 'fill')                                # JR NZ,fill
lab('pass')
code.extend([0x21, START & 0xFF, START >> 8])   # LD HL,START
lab('check')
code.extend([0x7D, 0xAC, 0xA9, 0xBE])           # LD A,L / XOR H / XOR C / CP (HL)
jr(0x28, 'ok')                                  # JR Z,ok
code.append(0x13)                               # INC DE
lab('ok')
code.extend([0x2F, 0x77])                       # CPL / LD (HL),A   the complement for the next pass
code.extend([0x23, 0x7C, 0xFE, END_HI])         # INC HL / LD A,H / CP END_HI
jr(0x20, 'check')                               # JR NZ,check
code.extend([0x79, 0x2F, 0x4F])                 # LD A,C / CPL / LD C,A
code.extend([0xC5, 0xD5, 0x7A]); call(PRTHX)    # PUSH BC / PUSH DE / LD A,D / CALL PRTHX
code.extend([0xD1, 0xD5, 0x7B]); call(PRTHX)    # POP DE / PUSH DE / LD A,E / CALL PRTHX
call(PRNTS)                                     # a space
code.extend([0xD1, 0xC1])                       # POP DE / POP BC
jr(0x18, 'pass')                                # JR pass

for pos, n in fix:
    d = labels[n] - (pos + 1)
    assert -128 <= d <= 127
    code[pos] = d & 0xFF

name = b'MEMTEST'
hdr = bytearray(128)
hdr[0] = 0x01
hdr[1:1 + len(name)] = name
for i in range(1 + len(name), 18): hdr[i] = 0x0D
hdr[18], hdr[19] = len(code) & 0xFF, len(code) >> 8
hdr[20], hdr[21] = ORG & 0xFF, ORG >> 8
hdr[22], hdr[23] = ORG & 0xFF, ORG >> 8
out = sys.argv[1] if len(sys.argv) > 1 else 'memtest.mzf'
open(out, 'wb').write(bytes(hdr) + bytes(code))
print(f'{out}: {len(code)} bytes of code')
