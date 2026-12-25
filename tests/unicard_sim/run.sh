#!/bin/sh
# Host-side protocol harness for src/mz_devices/unicard.cpp (see docs/design/unicard-migration-plan.md)
set -e
cd "$(dirname "$0")"
R=../../src
g++ -std=c++17 -O1 -w -DUNICARD_HOST_SIM -I stubs -I $R -I $R/mz_devices -I $R/byte_source \
    sim.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_net.cpp $R/net_relay.cpp $R/byte_source/sharpmz_ascii.c $R/tz.c $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp -o /tmp/unicard_sim
/tmp/unicard_sim

# The Settings forms per board class (setup_form.cpp is compiled for one
# board): the Devices page of the default ini, the port checks
awk '/^const char mzpico_default_ini\[\] =/{p=1;next} p&&/^void /{exit} p' $R/fatfs_disk.c > /tmp/forms_default_ini.inc
for v in "frugal" "deluxe -DBOARD_DELUXE" "deluxe_w -DBOARD_DELUXE -DUSE_PICO_W" "frugal_w -DUSE_PICO_W"; do
    set -- $v
    name=$1; shift
    g++ -std=c++17 -O1 -w "$@" -DFORMS_BOARD=\"$name\" -I $R -I /tmp forms.cpp $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp -o /tmp/forms_test_$name
    /tmp/forms_test_$name
done

# The scrambled WiFi password (src/wifi_secret.cpp): the Pico W code paths of
# unicard.cpp and the forms on the host (WIFI_SECRET_SIM), see wifi.cpp
g++ -std=c++17 -O1 -w -DUNICARD_HOST_SIM -DWIFI_SECRET_SIM -I stubs -I $R -I $R/mz_devices -I $R/byte_source \
    wifi.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_net.cpp $R/mz_devices/unicard_wifi.cpp $R/wifi_secret.cpp $R/net_relay.cpp $R/byte_source/sharpmz_ascii.c $R/tz.c $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp -o /tmp/unicard_wifi_sim
/tmp/unicard_wifi_sim
# ... and the same file as a board without WiFi has it: the masking only
g++ -std=c++17 -O1 -w -DUNICARD_HOST_SIM -I stubs -I $R -I $R/mz_devices -I $R/byte_source \
    wifi.cpp stubs/ff_posix.cpp stubs/posix_dir.cpp $R/mz_devices/unicard.cpp $R/mz_devices/unicard_net.cpp $R/mz_devices/unicard_wifi.cpp $R/wifi_secret.cpp $R/net_relay.cpp $R/byte_source/sharpmz_ascii.c $R/tz.c $R/ini_catalog.cpp $R/setup_form.cpp $R/setup_picker.cpp $R/dev_ports.cpp -o /tmp/unicard_wifi_sim_now
/tmp/unicard_wifi_sim_now
sh ../wifi_secret/run.sh
