#!/bin/sh
# Host test of the firmware update (issues #62 and #63): the file check
# (src/fw_image.cpp), the session with the real FatFS on an emulated SD card
# (src/fw_session.cpp, fw_lba.cpp) and the installer (src/fw_install.c) on an
# emulated flash chip whose power is cut at every step. See test.cpp.
# Then the download (src/fw_fetch.cpp) from a server made up here, and the
# signatures (src/fw_sign.cpp) made by scripts/fw_sign.py.
# Optional arguments: .uf2 files of real builds; they are only checked.
set -e
cd "$(dirname "$0")"
R=../../src
FF=../../external/fatfs-sdk/src/ff15/source
OUT=${TMPDIR:-/tmp}/fw_update_test
. ./crypto.sh
SAN="-fsanitize=address,undefined"
D="-DFWUP_HOST -DBOARD_DELUXE -DPICO_FLASH_SIZE_BYTES=2097152 -DMZPICO_FS_BASE=0xE0000 -DMZPICO_VERSION=\"v0.8.0\" $CRYPTO_FLAGS"
S="-I ../cow_ramdisk/stubs -I $R -I $FF"
# (a wait without a number succeeds whatever happened)
P=
for f in ff ffunicode ffsystem; do cc -O1 -w $S -c $FF/$f.c -o $OUT.$f.o & P="$P $!"; done
cc -std=c11 -O2 -Wall -Wextra $SAN $D -I $R -c $R/fw_install.c -o $OUT.install.o & P="$P $!"
for p in $P; do wait $p; done
g++ -std=c++17 -O2 -g -Wall -Wextra -Wno-missing-field-initializers $SAN $D $S test.cpp $R/fw_image.cpp $R/fw_mark.cpp $R/fw_session.cpp $R/fw_lba.cpp $R/fw_sign.cpp $R/fw_fetch.cpp $R/piece_file.cpp \
    $OUT.install.o $OUT.ff.o $OUT.ffunicode.o $OUT.ffsystem.o $CRYPTO.a -o $OUT
FW_SIGN=$CROOT/scripts/fw_sign.py FW_KEYS=$CRYPTO.d $OUT "$@"
sh speed.sh
