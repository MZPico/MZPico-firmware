#!/bin/sh
# Host test of receiving files over WiFi (issue #66): the web server
# (src/rest_api.cpp) and the hand-over between the cores (src/receive.cpp) with
# FatFS on a volume in memory, driven by test.py as a browser would. Twice: with
# the checks for memory errors and with those for races between the two cores.
set -e
cd "$(dirname "$0")"
. ../fw_update/crypto.sh
R=../../src
FF=../../external/fatfs-sdk/src/ff15/source
T=$(mktemp -d); trap 'rm -rf "$T" $CRYPTO.d $CRYPTO.a' EXIT
I="-DUSE_PICO_W -DREST_API_PORT=0 -DREST_API_PORT_OLD=-1 -DREST_TEST_PEER -DMZPICO_VERSION=\"v-test\" -DPICO_FLASH_SIZE_BYTES=2097152 -I $T -I stubs -I $R -I $FF $CRYPTO_FLAGS"
python3 ../../scripts/gen_web_page.py ../../web/index.html $T/web_page.hpp >/dev/null
# the ring given back while the other core may still write into it: stress.cpp
stress() {
    g++ -std=c++17 -O1 -g -w $2 -I stubs -I $R -I $FF stress.cpp $R/receive.cpp $R/piece_file.cpp -pthread -o $T/stress.$1 || return 1
    $T/stress.$1 4 > $T/stress.$1.log 2>&1 || { cat $T/stress.$1.log; echo "receive stress ($1): FAILED"; return 1; }
    echo "receive stress ($1): $(tail -1 $T/stress.$1.log)"
}
one() {
    for f in ff ffunicode ffsystem; do cc -O1 -g -w $2 $I -c $FF/$f.c -o $T/$1.$f.o || return 1; done
    g++ -std=c++17 -O1 -g -Wall -Wextra -Wno-missing-field-initializers $2 $I card.cpp lwip.cpp $R/rest_api.cpp $R/receive.cpp $R/piece_file.cpp $R/web_job.cpp $R/web_snap.cpp $R/web_auth.cpp \
        $T/$1.ff.o $T/$1.ffunicode.o $T/$1.ffsystem.o $CRYPTO.a -pthread -o $T/$1 || return 1
    python3 test.py $T/$1 $1
}
one memory "-fsanitize=address,undefined" & A=$!
one races "-fsanitize=thread" & B=$!
F=0
wait $A || F=1
wait $B || F=1
stress memory "-fsanitize=address,undefined" || F=1
stress races "-fsanitize=thread" || F=1
exit $F
