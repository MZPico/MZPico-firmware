#!/bin/sh
# Host test of the jobs for core 1 (src/web_job.cpp, src/web_snap.cpp) and
# their calls in the web server (src/rest_api.cpp, WEB_DEV): the card of
# tests/receive with a second thread that plays the MZ-800 sending IDLE.
# Twice: with the checks for memory errors and with those for races.
set -e
cd "$(dirname "$0")"
. ../fw_update/crypto.sh
R=../../src
C=../receive
FF=../../external/fatfs-sdk/src/ff15/source
T=$(mktemp -d); trap 'rm -rf "$T" $CRYPTO.d $CRYPTO.a' EXIT
I="-DUSE_PICO_W -DWEB_DEV -DREST_API_PORT=0 -DREST_API_PORT_OLD=-1 -DREST_TEST_PEER -DMZPICO_VERSION=\"v-test\" -DPICO_FLASH_SIZE_BYTES=2097152 -I $T -I $C/stubs -I $R -I $FF $CRYPTO_FLAGS"
python3 ../../scripts/gen_web_page.py ../../web/index.html $T/web_page.hpp >/dev/null
one() {
    for f in ff ffunicode ffsystem; do cc -O1 -g -w $2 $I -c $FF/$f.c -o $T/$1.$f.o || return 1; done
    g++ -std=c++17 -O1 -g -Wall -Wextra -Wno-missing-field-initializers $2 $I $C/card.cpp $C/lwip.cpp $R/rest_api.cpp $R/receive.cpp $R/piece_file.cpp \
        $R/web_job.cpp $R/web_snap.cpp $R/web_auth.cpp $T/$1.ff.o $T/$1.ffunicode.o $T/$1.ffsystem.o $CRYPTO.a -pthread -o $T/$1 || return 1
    python3 test.py $T/$1 $1
}
one memory "-fsanitize=address,undefined" & A=$!
one races "-fsanitize=thread" & B=$!
F=0
wait $A || F=1
wait $B || F=1
exit $F
