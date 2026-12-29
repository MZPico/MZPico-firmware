#!/bin/sh
# The packed WiFi firmware (#72) on the host: scripts/gen_cyw43_fw.py and
# src/wifi_fw.c against the SDK's image (see test.c). Also shows that the
# SDK's cyw43_ll.c still takes the generator's three changes.
set -e
cd "$(dirname "$0")"
R=../..
SDK=$R/external/pico-sdk/lib/cyw43-driver
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
python3 $R/scripts/gen_cyw43_fw.py $SDK/firmware/w43439A0_7_95_49_00_combined.h $SDK/src/cyw43_ll.c "$T" > /dev/null
grep -q mzpico_cyw43_fw_block "$T/cyw43_ll_packed.c"
${CC:-cc} -O1 -g -fsanitize=address,undefined -Wall -I "$T" -I $R/src -I $SDK/firmware -Wl,--wrap=malloc -Wl,--wrap=free \
    test.c ref.c $R/src/wifi_fw.c $R/src/inflate.c -o "$T/t"
"$T/t"
