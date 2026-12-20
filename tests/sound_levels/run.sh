#!/bin/sh
# Host test of the real SN76489Device levels (AUDIOSET mapping, readConfig clamps)
set -e
cd "$(dirname "$0")"
R=../../src
g++ -std=c++17 -O1 -w -DBOARD_DELUXE -I ../unicard_sim/stubs -I $R -I $R/mz_devices \
    test.cpp $R/mz_devices/sn76489.cpp -o ${TMPDIR:-/tmp}/sound_levels_test
${TMPDIR:-/tmp}/sound_levels_test
