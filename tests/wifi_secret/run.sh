#!/bin/sh
# Host test of the WiFi password scrambling (src/wifi_secret.cpp)
set -e
cd "$(dirname "$0")"
R=../../src
I=../../external/iniparser/src
gcc -O1 -w -I stubs -c $I/iniparser.c -o /tmp/wifi_secret_iniparser.o
gcc -O1 -w -I stubs -c $I/dictionary.c -o /tmp/wifi_secret_dictionary.o
g++ -std=c++17 -O1 -Wall -DWIFI_SECRET_SIM -I $R -I stubs -I $I test.cpp $R/wifi_secret.cpp /tmp/wifi_secret_iniparser.o /tmp/wifi_secret_dictionary.o -o /tmp/wifi_secret_test
/tmp/wifi_secret_test
