#!/bin/bash
# lldiff.sh ref.elf new.elf : compare the machine code of the bus hot path
norm() { # elf sym
  arm-none-eabi-objdump -d --no-show-raw-insn --disassemble="$2" "$1" | awk '/^[0-9a-f]+ <.*>:$/{p=1;next} p&&NF' \
   | sed -E 's/^\s*[0-9a-f]+:\s*//; s/\b[0-9a-f]{8}\b/ADDR/g; s/0x[0-9a-f]{8}\b/ADDR/g; s/@ \(ADDR <[^>]*>\)//; s/; \(ADDR <[^>]*>\)//; s/<([A-Za-z_0-9.]+)\+0x[0-9a-f]+>/<\1+N>/g; s/\s+$//' \
   | sed -E 's/^(b[a-z.]*|bl|cb[n]?z)\s+ADDR/\1 ADDR/'
}
rc=0
for s in _ZL11listen_loopv _ZL15restart_bus_smsv _ZL13reset_handlerv _ZN15MZDeviceManager10handleReadEhPhh _ZN15MZDeviceManager11handleWriteEhhh; do
  a=$(norm "$1" $s); b=$(norm "$2" $s)
  na=$(echo "$a" | grep -vc '^\.word'); nb=$(echo "$b" | grep -vc '^\.word')
  if [ -z "$a" ] || [ -z "$b" ]; then echo "$s: MISSING (ref ${#a} new ${#b})"; rc=1; continue; fi
  if [ "$a" == "$b" ]; then echo "$s: identical ($na instructions)"; else echo "$s: DIFFERENT ($na vs $nb)"; diff <(echo "$a") <(echo "$b") | head -20; rc=1; fi
done
# raw bytes of listen_loop too (position-independent parts only differ by literal pool / bl offsets)
exit $rc
