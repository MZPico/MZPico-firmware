#!/bin/sh
# The packed images of the harnesses, made by the firmware's own generator
# into $1: emb_basic.hpp (the real 42 KB BASIC) and emb_setup.hpp (a stand-in
# that starts 01 'S' 'E' 'T', 128-byte header + 500 bytes). Menu and
# explorer are the plain stand-ins in stubs/.
set -e
H=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
python3 "$H/../../scripts/gen_mzf_array.py" --pack "$H/../../src/mzf_basic.hpp" "$1/emb_basic.hpp" > /dev/null
python3 - > "$1/setup_stub.hpp" <<'PY'
d = bytes([1]) + b'SET' + b'\r' * 14 + bytes(110) + bytes((i * 7 + i // 9) & 0xFF or 1 for i in range(500))
print('static const uint8_t setup_stub[] = {' + ','.join('0x%02X' % b for b in d) + '};')
PY
python3 "$H/../../scripts/gen_mzf_array.py" --pack "$1/setup_stub.hpp" "$1/emb_setup.hpp" > /dev/null
