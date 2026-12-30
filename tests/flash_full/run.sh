#!/bin/sh
# A full flash:/ on the real FatFS and the real src/flash_fs.c over an
# emulated NOR chip: what a save answers, and that an image that does not
# fit never fills the volume. See test.cpp.
set -e
cd "$(dirname "$0")"
R=../../src
C=../cow_ramdisk
FF=../../external/fatfs-sdk/src/ff15/source
. ../fw_update/crypto.sh
OUT=$(mktemp -d); trap 'rm -rf "$OUT" $CRYPTO.d $CRYPTO.a' EXIT
SAN="-fsanitize=address,undefined"
D="-DMZPICO_FS_BASE=0xE0000"
for f in ff ffunicode ffsystem; do cc -O1 -w -I $C/stubs -I $R -I $FF -c $FF/$f.c -o $OUT/$f.o & done
cc -O1 -g -w $SAN -I $C/stubs -I $R $D -c $R/flash_fs.c -o $OUT/flash_fs.o &
# (quoted includes look beside the source first: copies, so the stubs win)
cp $R/byte_source/file_source.cpp $R/byte_source/file_source.hpp $R/byte_source/cached_source.cpp $R/byte_source/cached_source.hpp $R/byte_source/byte_source.hpp $OUT/
wait
# the unicard device with its harness' stubs, but the real ff.h
mkdir $OUT/u
for h in ../unicard_sim/stubs/*.h*; do [ "$(basename $h)" = ff.h ] || cp $h $OUT/u/; done
../unicard_sim/gen_emb.sh $OUT/u
cc -O1 -w -I $R -c $R/inflate.c -o $OUT/inflate.o
PAGES="$R/setup_changes.cpp $R/setup_page_config.cpp $R/setup_page_drives.cpp $R/setup_page_ramdisks.cpp $R/setup_page_menu.cpp $R/setup_page_sram.cpp $R/setup_page_update.cpp $R/setup_page_receive.cpp"
{ echo '#include "default_ini.h"'; sed -n '/^const char mzpico_default_ini\[\] =/,/^    "\\r\\n";/p' $R/fatfs_disk.c; } > $OUT/default_ini.cpp
for f in draft.cpp $OUT/default_ini.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_draft.cpp $R/mz_devices/unicard_wifi.cpp $R/mz_devices/unicard_web.cpp $R/ini_move.cpp $R/mz_devices/unicard_net.cpp $R/net_relay.cpp $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES $R/setup_page_ramdisks_env.cpp $R/setup_page_sram_env.cpp $R/ini_check.cpp $R/ini_check_run.cpp $R/mz_devices/unicard_update.cpp $R/fw_image.cpp $R/fw_mark.cpp $R/fw_session.cpp $R/fw_sign.cpp $R/fw_fetch.cpp $R/piece_file.cpp $R/receive.cpp $R/web_job.cpp $R/web_snap.cpp $R/mz_devices/unicard_receive.cpp ../unicard_sim/fw_stub.cpp; do
    g++ -std=c++17 -O1 -g -w $SAN -DUNICARD_HOST_SIM -DPICO_FLASH_SIZE_BYTES=2097152 $D $CRYPTO_FLAGS -I $OUT/u -I $R -I $R/mz_devices -I $R/byte_source -I $FF -c $f -o $OUT/u_$(basename $f .cpp).o &
done
cc -O1 -w -c $R/byte_source/sharpmz_ascii.c -o $OUT/sharpmz.o; cc -O1 -w -I $R -c $R/tz.c -o $OUT/tz.o
wait
g++ -std=c++17 -O1 -g -w $SAN $D -I stubs -I $C/stubs -I $OUT -I $R -I $FF \
    test.cpp $OUT/file_source.cpp $OUT/cached_source.cpp $C/flash_sim.cpp $R/ini_edit.cpp $OUT/*.o $CRYPTO.a -o $OUT/t
$OUT/t
