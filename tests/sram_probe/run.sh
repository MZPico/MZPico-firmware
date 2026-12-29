#!/bin/sh
# The ROM's SRAM card probe, load and save against the real sramdisk.cpp
# (see probe.cpp). The built-in images are the unicard harness's stand-ins.
set -e
cd "$(dirname "$0")"
R=../../src
U=../unicard_sim/stubs
../unicard_sim/gen_emb.sh /tmp/sram_probe_emb
g++ -std=c++17 -O1 -w -DUNICARD_HOST_SIM -I $U -I /tmp/sram_probe_emb -I $R -I $R/mz_devices -I $R/byte_source \
    probe.cpp $R/mz_devices/sramdisk.cpp $R/byte_source/mzf_sram_ram_source.cpp $R/byte_source/mzf_sram_file_source.cpp \
    $R/byte_source/cached_source.cpp $U/ff_posix.cpp $U/posix_dir.cpp -o /tmp/sram_probe
/tmp/sram_probe
