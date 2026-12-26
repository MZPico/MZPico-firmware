#!/bin/sh
# Host test of src/ini_check.cpp, the INICHECK (unicard 0xB3) test-parse of
# mzpico.ini: the default ini is clean on every board, and each problem
# class gives its record. The default ini is taken from src/fatfs_disk.c.
set -e
cd "$(dirname "$0")"
R=../../src
OUT=${TMPDIR:-/tmp}/ini_check_test
sed -n '/^const char mzpico_default_ini\[\] =/,/^    "\\r\\n";/p' $R/fatfs_disk.c > $OUT.default_ini.inc
g++ -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -I $R -DDEFAULT_INI_INC="\"$OUT.default_ini.inc\"" \
    test.cpp $R/ini_check.cpp $R/dev_ports.cpp $R/ini_catalog.cpp -o $OUT
$OUT
