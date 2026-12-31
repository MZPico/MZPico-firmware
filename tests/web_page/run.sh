#!/bin/sh
# The web interface's page (web/index.html): its script run by node against
# the host card of tests/receive - pairing, logging in, the status as the
# page shows it - and its SHA-256 against node's. Needs node 18 or newer.
set -e
cd "$(dirname "$0")"
command -v node >/dev/null || { echo "web_page: no node here, skipped"; exit 0; }
. ../fw_update/crypto.sh
R=../../src
C=../receive
FF=../../external/fatfs-sdk/src/ff15/source
T=$(mktemp -d); trap 'rm -rf "$T" $CRYPTO.d $CRYPTO.a' EXIT
python3 ../../scripts/gen_web_page.py ../../web/index.html $T/web_page.hpp
I="-DUSE_PICO_W -DWEB_DEV -DREST_API_PORT=0 -DREST_API_PORT_OLD=-1 -DREST_TEST_PEER -DMZPICO_VERSION=\"v-test\" -DPICO_FLASH_SIZE_BYTES=2097152 -I $T -I $C/stubs -I $R -I $FF $CRYPTO_FLAGS"
for f in ff ffunicode ffsystem; do cc -O1 -g -w $I -c $FF/$f.c -o $T/$f.o; done
g++ -std=c++17 -O1 -g -w $I $C/card.cpp $C/lwip.cpp $R/rest_api.cpp $R/receive.cpp $R/piece_file.cpp \
    $R/web_job.cpp $R/web_snap.cpp $R/web_auth.cpp $T/ff.o $T/ffunicode.o $T/ffsystem.o $CRYPTO.a -pthread -o $T/card
node sha.js ../../web/index.html
python3 drive.py $T/card
