#!/bin/sh
# Host test of src/tz.c, the card's POSIX TZ evaluator (clock.cpp)
set -e
cd "$(dirname "$0")"
OUT=${TMPDIR:-/tmp}/clock_tz_test
cc -O1 -Wall -Wextra -I ../../src test.c ../../src/tz.c -o $OUT
$OUT
