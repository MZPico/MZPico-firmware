#!/bin/sh
# How long one step of the signature check and the whole of it take on the
# card: the firmware's own code on QEMU, one nanosecond an instruction, taken
# as 1.5 cycles each at 180 MHz. The Z80 stands still for a step.
# Skipped without arm-none-eabi-gcc or qemu-system-arm.
set -e
cd "$(dirname "$0")"
if ! command -v arm-none-eabi-gcc >/dev/null || ! command -v qemu-system-arm >/dev/null; then
    echo "fw_sign speed: skipped (needs arm-none-eabi-gcc and qemu-system-arm)"; exit 0
fi
. ./crypto.sh
python3 - $CRYPTO.d <<'PY'
import subprocess, sys
d = sys.argv[1]
der = subprocess.run(["openssl", "pkeyutl", "-sign", "-inkey", d + "/spare.pem"], input=bytes(range(32)), capture_output=True, check=True).stdout
n = der[3]; r = der[4:4 + n]; s = der[6 + n:]
raw = r.lstrip(b"\0").rjust(32, b"\0") + s.lstrip(b"\0").rjust(32, b"\0")
open(d + "/sig.h", "w").write("static const unsigned char SIG[64] = {%s};\n" % ",".join(map(str, raw)))
PY
CPU="-mcpu=cortex-m0plus -mthumb -Os -w -ffunction-sections -Wl,--gc-sections"
for f in sha256 ecdsa ecp ecp_curves bignum bignum_core platform_util constant_time asn1parse asn1write; do
    arm-none-eabi-gcc $CPU $CRYPTO_FLAGS -I ../../src -c $CLIB/library/$f.c -o $CRYPTO.d/m0_$f.o &
done
wait
arm-none-eabi-g++ $CPU -fno-exceptions -fno-rtti $CRYPTO_FLAGS -I ../../src -I $CRYPTO.d speed.cpp ../../src/fw_sign.cpp $CRYPTO.d/m0_*.o \
    -nostartfiles -T ../core_stack/link.ld --specs=nano.specs --specs=nosys.specs -o $CRYPTO.d/speed.elf >$CRYPTO.d/log 2>&1 || { cat $CRYPTO.d/log; exit 1; }
timeout 60 qemu-system-arm -M mps2-an385 -cpu cortex-m3 -icount shift=0 -nographic -monitor none -serial none \
    -semihosting-config enable=on,target=native -kernel $CRYPTO.d/speed.elf
