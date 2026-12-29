#!/bin/sh
# Drives the web-job spike (issue #87, src/web_spike.hpp) from a PC.
#   spike.sh <card address> <way b|c|d> <op spin|list> [us] [n] [gap ms]
# Starts n slices and prints the card's counters once a second until they
# are done. Needs a firmware built with -DWEB_SPIKE=ON.
#   spike.sh 192.168.1.50 d spin 5000 200 50
set -e
[ $# -ge 3 ] || { sed -n 2,7p "$0"; exit 1; }
H=$1; W=$2; OP=$3; US=${4:-1000}; N=${5:-20}; GAP=${6:-100}
U="http://$H:8080/api/spike"
curl -sS -m 5 "$U?way=$W&op=$OP&us=$US&n=$N&gap=$GAP" > /dev/null || { echo "the card does not answer at $H (address? spike firmware?)"; exit 1; }
while :; do
    sleep 1
    J=$(curl -s -m 5 "$U") || { echo "(no answer just now)"; continue; }
    echo "$J"
    case "$J" in *'"left":0,'*) break ;; esac
done
