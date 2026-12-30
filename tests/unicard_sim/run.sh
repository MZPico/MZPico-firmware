#!/bin/sh
# Host-side harnesses around src/mz_devices/unicard.cpp and the Settings pages
# (see docs/design/unicard-migration-plan.md, docs/design/settings-forms.md).
# All programs are compiled at once, then run one after the other.
set -e
cd "$(dirname "$0")"
. ../fw_update/crypto.sh
R=../../src
# the packed built-in images (#73), by the firmware's generator
./gen_emb.sh /tmp/unicard_sim_emb
I="-DPICO_FLASH_SIZE_BYTES=2097152 -DMZPICO_FS_BASE=0xE0000 -I stubs -I /tmp/unicard_sim_emb -I $R -I $R/mz_devices -I $R/byte_source $CRYPTO_FLAGS"
# the pages in files of their own: setup_form.cpp calls into all of them
PAGES="$R/setup_changes.cpp $R/setup_page_config.cpp $R/setup_page_drives.cpp $R/setup_page_ramdisks.cpp $R/setup_page_menu.cpp $R/setup_page_sram.cpp $R/setup_page_update.cpp $R/setup_page_receive.cpp $R/fw_mark.cpp"
FORMS="$R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES"
ENV="$R/setup_page_ramdisks_env.cpp $R/setup_page_sram_env.cpp $R/mz_devices/setup_drives_live.cpp"
UNICARD="stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_draft.cpp $R/mz_devices/unicard_wifi.cpp $R/mz_devices/unicard_web.cpp $R/mz_devices/unicard_update.cpp $R/fw_image.cpp $R/fw_session.cpp $R/fw_sign.cpp $R/fw_fetch.cpp $R/piece_file.cpp $R/receive.cpp $R/web_job.cpp $R/web_snap.cpp $R/mz_devices/unicard_receive.cpp fw_stub.cpp $R/mz_devices/unicard_net.cpp $R/net_relay.cpp $R/ini_edit.cpp $R/ini_move.cpp $R/ini_check.cpp $R/ini_check_run.cpp $R/byte_source/sharpmz_ascii.c $R/tz.c /tmp/unicard_sim_inflate.o $FORMS $ENV /tmp/unicard_sim_default_ini.cpp $CRYPTO.a"
FAILED=$(mktemp); trap 'rm -rf "$FAILED" $CRYPTO.d $CRYPTO.a' EXIT
build() { { g++ -std=c++17 -O1 -w "$@" || echo "$*" >> "$FAILED"; } & }

sed -n '/^const char mzpico_default_ini\[\] =/,/^    "\\r\\n";/p' $R/fatfs_disk.c > /tmp/unicard_sim.default_ini.inc
awk '/^const char mzpico_default_ini\[\] =/{p=1;next} p&&/^void /{exit} p' $R/fatfs_disk.c > /tmp/forms_default_ini.inc
{ echo '#include "default_ini.h"'; cat /tmp/unicard_sim.default_ini.inc; } > /tmp/unicard_sim_default_ini.cpp

cc -O1 -w -I $R -c $R/inflate.c -o /tmp/unicard_sim_inflate.o
# the protocol, and the pages through FORM
build -DUNICARD_HOST_SIM $I sim.cpp $UNICARD -o /tmp/unicard_sim
# The Settings forms per board class (setup_form.cpp is compiled for one
# board): the Devices page of the default ini, the port checks, which page a
# change belongs to; the RAM disks page (issue #30); the SRAM card's rows
# (issue #43)
BOARDS="frugal deluxe deluxe_w frugal_w"
for name in $BOARDS; do
    case $name in
    frugal) B="" ;; deluxe) B="-DBOARD_DELUXE" ;; deluxe_w) B="-DBOARD_DELUXE -DUSE_PICO_W" ;; frugal_w) B="-DUSE_PICO_W" ;;
    esac
    build $B -DFORMS_BOARD=\"$name\" -DPICO_FLASH_SIZE_BYTES=2097152 -DMZPICO_FS_BASE=0xE0000 $CRYPTO_FLAGS -I $R -I /tmp forms.cpp $FORMS forms_env.cpp forms_sram_env.cpp -o /tmp/forms_test_$name
    build $B -DFORMS_BOARD=\"$name\" -DPICO_FLASH_SIZE_BYTES=2097152 -DMZPICO_FS_BASE=0xE0000 $CRYPTO_FLAGS -I $R -I /tmp forms_ramdisks.cpp $R/ini_check.cpp $FORMS forms_sram_env.cpp -o /tmp/forms_ramdisks_$name
    build $B -DFORMS_BOARD=\"$name\" -DPICO_FLASH_SIZE_BYTES=2097152 -DMZPICO_FS_BASE=0xE0000 $CRYPTO_FLAGS -I $R -I /tmp forms_sram.cpp $R/ini_check.cpp $FORMS -o /tmp/forms_sram_$name
done
# The Drives page against the real floppy controller and Quick Disk: what a
# SET mounts, what a discard and a Z80 reset bring back
build -DUNICARD_HOST_SIM -I stubs_real $I drives_real.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/fdc.cpp $R/mz_devices/qd.cpp \
    $R/byte_source/cached_source.cpp $R/byte_source/file_source.cpp $R/byte_source/fdc_dir_source.cpp $R/byte_source/qd_dir_source.cpp $R/byte_source/sharpmz_ascii.c \
    $FORMS $ENV -o /tmp/drives_real
# The scrambled WiFi password (src/wifi_secret.cpp): the Pico W code paths of
# unicard.cpp and the forms on the host (WIFI_SECRET_SIM), see wifi.cpp
build -DUNICARD_HOST_SIM -DWIFI_SECRET_SIM $I wifi.cpp $UNICARD $R/wifi_secret.cpp -o /tmp/unicard_wifi_sim
# ... and the same file as a board without WiFi has it: the masking only
build -DUNICARD_HOST_SIM $I wifi.cpp $UNICARD $R/wifi_secret.cpp -o /tmp/unicard_wifi_sim_now
# Setup's unsaved changes (unicard_draft.cpp), see draft.cpp: with the page
# list and the key catalog of a Deluxe W, the only two files that need to know
D="-g -fsanitize=address,undefined"
{ { g++ -std=c++17 -O1 -w $D -DBOARD_DELUXE -DUSE_PICO_W $CRYPTO_FLAGS -I $R -c $R/setup_form.cpp -o /tmp/draft_form.o && g++ -std=c++17 -O1 -w $D -DBOARD_DELUXE -DUSE_PICO_W $CRYPTO_FLAGS -I $R -c $R/ini_catalog.cpp -o /tmp/draft_catalog.o &&
    g++ -std=c++17 -O1 -w $D -Wl,--wrap=malloc -DUNICARD_HOST_SIM -DWIFI_SECRET_SIM $I draft.cpp $(echo $UNICARD | sed "s,$R/setup_form.cpp,/tmp/draft_form.o,; s,$R/ini_catalog.cpp,/tmp/draft_catalog.o,") $R/wifi_secret.cpp $R/web_auth.cpp -o /tmp/unicard_draft; } || echo draft.cpp >> "$FAILED"; } &
wait
if [ -s "$FAILED" ]; then echo "did not compile:"; cat "$FAILED"; exit 1; fi

/tmp/unicard_sim
for name in $BOARDS; do /tmp/forms_test_$name; /tmp/forms_ramdisks_$name; /tmp/forms_sram_$name; done
/tmp/drives_real
/tmp/unicard_wifi_sim
/tmp/unicard_wifi_sim_now
FW_SIGN=$CROOT/scripts/fw_sign.py FW_KEYS=$CRYPTO.d /tmp/unicard_draft
sh ../wifi_secret/run.sh
