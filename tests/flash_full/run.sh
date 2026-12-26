#!/bin/sh
# A full flash:/ on the real FatFS and the real src/flash_fs.c over an
# emulated NOR chip: what a save answers, and that an image that does not
# fit never fills the volume. See test.cpp.
set -e
cd "$(dirname "$0")"
R=../../src
C=../cow_ramdisk
FF=../../external/fatfs-sdk/src/ff15/source
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
SAN="-fsanitize=address,undefined"
D="-DMZPICO_FS_BASE=0xE0000"
for f in ff ffunicode ffsystem; do cc -O1 -w -I $C/stubs -I $R -I $FF -c $FF/$f.c -o $OUT/$f.o & done
cc -O1 -g -w $SAN -I $C/stubs -I $R $D -c $R/flash_fs.c -o $OUT/flash_fs.o &
# (quoted includes look beside the source first: copies, so the stubs win)
cp $R/byte_source/file_source.cpp $R/byte_source/file_source.hpp $R/byte_source/cached_source.cpp $R/byte_source/cached_source.hpp $R/byte_source/byte_source.hpp $OUT/
wait
g++ -std=c++17 -O1 -g -w $SAN $D -I stubs -I $C/stubs -I $OUT -I $R -I $FF \
    test.cpp $OUT/file_source.cpp $OUT/cached_source.cpp $C/flash_sim.cpp $R/ini_edit.cpp $R/ini_move.cpp $OUT/*.o -o $OUT/t
$OUT/t
