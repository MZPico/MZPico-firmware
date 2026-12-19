#!/bin/sh
# Host test of the NET link's inbound ring (src/net_relay.cpp) and the device
# state fed from it (src/mz_devices/unicard_net.cpp): what arrives while the
# Z80 issues no NET command is kept, and an overflow is reported, not frozen.
set -e
cd "$(dirname "$0")"
R=../../src
BIN=$(mktemp -d)
trap 'rm -rf "$BIN"' EXIT
g++ -std=c++17 -O1 -Wall -DNET_RELAY_HOST_TEST -I $R -I $R/mz_devices \
    test.cpp $R/net_relay.cpp $R/mz_devices/unicard_net.cpp -o "$BIN/net_queue_test"
"$BIN/net_queue_test"
