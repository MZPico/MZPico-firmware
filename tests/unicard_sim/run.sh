#!/bin/sh
# Host-side protocol harness for src/mz_devices/unicard.cpp (see docs/design/unicard-migration-plan.md)
set -e
cd "$(dirname "$0")"
R=../../src
# the pages in files of their own: setup_form.cpp calls into all of them
PAGES="$R/setup_page_drives.cpp $R/setup_page_ramdisks.cpp $R/setup_page_menu.cpp $R/setup_page_sram.cpp"
sed -n '/^const char mzpico_default_ini\[\] =/,/^    "\\r\\n";/p' $R/fatfs_disk.c > /tmp/unicard_sim.default_ini.inc
g++ -std=c++17 -O1 -w -DUNICARD_HOST_SIM -DDEFAULT_INI_INC='"/tmp/unicard_sim.default_ini.inc"' -I stubs -I $R -I $R/mz_devices -I $R/byte_source \
    sim.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_draft.cpp $R/ini_edit.cpp $R/ini_move.cpp $R/mz_devices/unicard_net.cpp $R/mz_devices/unicard_wifi.cpp $R/net_relay.cpp $R/byte_source/sharpmz_ascii.c $R/tz.c $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES $R/setup_page_ramdisks_env.cpp $R/setup_page_sram_env.cpp $R/mz_devices/setup_drives_live.cpp $R/ini_check.cpp $R/ini_check_run.cpp -o /tmp/unicard_sim
/tmp/unicard_sim

# The Settings forms per board class (setup_form.cpp is compiled for one
# board): the Devices page of the default ini, the port checks
awk '/^const char mzpico_default_ini\[\] =/{p=1;next} p&&/^void /{exit} p' $R/fatfs_disk.c > /tmp/forms_default_ini.inc
for v in "frugal" "deluxe -DBOARD_DELUXE" "deluxe_w -DBOARD_DELUXE -DUSE_PICO_W" "frugal_w -DUSE_PICO_W"; do
    set -- $v
    name=$1; shift
    g++ -std=c++17 -O1 -w "$@" -DFORMS_BOARD=\"$name\" -I $R -I /tmp forms.cpp $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES forms_env.cpp forms_sram_env.cpp -o /tmp/forms_test_$name
    /tmp/forms_test_$name
    # the RAM disks page (issue #30)
    g++ -std=c++17 -O1 -w "$@" -DFORMS_BOARD=\"$name\" -I $R -I /tmp forms_ramdisks.cpp $R/ini_check.cpp $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES forms_sram_env.cpp -o /tmp/forms_ramdisks_$name
    /tmp/forms_ramdisks_$name
    # the SRAM card's rows on its Devices sub-page (issue #43)
    g++ -std=c++17 -O1 -w "$@" -DFORMS_BOARD=\"$name\" -I $R -I /tmp forms_sram.cpp $R/ini_check.cpp $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES -o /tmp/forms_sram_$name
    /tmp/forms_sram_$name
done

# The Drives page against the real floppy controller and Quick Disk: what a
# SET mounts and what a Z80 reset keeps
g++ -std=c++17 -O1 -w -DUNICARD_HOST_SIM -I stubs_real -I stubs -I $R -I $R/mz_devices -I $R/byte_source \
    drives_real.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/fdc.cpp $R/mz_devices/qd.cpp \
    $R/byte_source/cached_source.cpp $R/byte_source/file_source.cpp $R/byte_source/fdc_dir_source.cpp $R/byte_source/qd_dir_source.cpp $R/byte_source/sharpmz_ascii.c \
    $R/mz_devices/setup_drives_live.cpp $PAGES $R/setup_page_ramdisks_env.cpp $R/setup_page_sram_env.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $R/ini_catalog.cpp -o /tmp/drives_real
/tmp/drives_real
# The scrambled WiFi password (src/wifi_secret.cpp): the Pico W code paths of
# unicard.cpp and the forms on the host (WIFI_SECRET_SIM), see wifi.cpp
g++ -std=c++17 -O1 -w -DUNICARD_HOST_SIM -DWIFI_SECRET_SIM -I stubs -I $R -I $R/mz_devices -I $R/byte_source \
    wifi.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_draft.cpp $R/ini_edit.cpp $R/ini_move.cpp $R/mz_devices/unicard_net.cpp $R/mz_devices/unicard_wifi.cpp $R/wifi_secret.cpp $R/net_relay.cpp $R/byte_source/sharpmz_ascii.c $R/tz.c $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES $R/setup_page_ramdisks_env.cpp $R/setup_page_sram_env.cpp $R/mz_devices/setup_drives_live.cpp $R/ini_check.cpp $R/ini_check_run.cpp -o /tmp/unicard_wifi_sim
/tmp/unicard_wifi_sim
# ... and the same file as a board without WiFi has it: the masking only
g++ -std=c++17 -O1 -w -DUNICARD_HOST_SIM -I stubs -I $R -I $R/mz_devices -I $R/byte_source \
    wifi.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_draft.cpp $R/ini_edit.cpp $R/ini_move.cpp $R/mz_devices/unicard_net.cpp $R/mz_devices/unicard_wifi.cpp $R/wifi_secret.cpp $R/net_relay.cpp $R/byte_source/sharpmz_ascii.c $R/tz.c $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES $R/setup_page_ramdisks_env.cpp $R/setup_page_sram_env.cpp $R/mz_devices/setup_drives_live.cpp $R/ini_check.cpp $R/ini_check_run.cpp -o /tmp/unicard_wifi_sim_now
/tmp/unicard_wifi_sim_now
sh ../wifi_secret/run.sh
# Settings' unsaved changes (unicard_draft.cpp), see draft.cpp
g++ -std=c++17 -O1 -g -w -fsanitize=address,undefined -Wl,--wrap=malloc -DUNICARD_HOST_SIM -DWIFI_SECRET_SIM -DDEFAULT_INI_INC='"/tmp/unicard_sim.default_ini.inc"' -I stubs -I $R -I $R/mz_devices -I $R/byte_source \
    draft.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_draft.cpp $R/ini_edit.cpp $R/ini_move.cpp $R/mz_devices/unicard_net.cpp $R/mz_devices/unicard_wifi.cpp $R/wifi_secret.cpp $R/net_relay.cpp $R/byte_source/sharpmz_ascii.c $R/tz.c $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp $PAGES $R/setup_page_ramdisks_env.cpp $R/setup_page_sram_env.cpp $R/mz_devices/setup_drives_live.cpp $R/ini_check.cpp $R/ini_check_run.cpp -o /tmp/unicard_draft
/tmp/unicard_draft
