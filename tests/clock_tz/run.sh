#!/bin/sh
# Host test of src/tz.c, the card's POSIX TZ evaluator (clock.cpp)
set -e
cd "$(dirname "$0")"
OUT=${TMPDIR:-/tmp}/clock_tz_test
cc -O1 -Wall -Wextra -I ../../src test.c ../../src/tz.c -o $OUT
$OUT
# ... and src/clock.cpp over a stub RTC (stubs/)
cc -O1 -c -I ../../src ../../src/tz.c -o $OUT.tz.o
g++ -std=c++17 -O1 -Wall -Wextra -I stubs -I ../../src clock.cpp ../../src/clock.cpp $OUT.tz.o -o $OUT.clock
$OUT.clock
