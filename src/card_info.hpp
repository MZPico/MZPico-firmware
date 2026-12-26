#pragma once
#include <stdint.h>

// CARDINFO (unicard 0x9D): a fixed little-endian record about the card,
// for the setup program's Card page. Layout version 3 (offsets):
//   0 u8  layout version (3; 2 lacked 56..60, 1 lacked 54..)
//   1 u8  board: bit0 Deluxe, bit7 Pico W
//   2 u8  flash size in MB
//   3 u8  mzpico.ini in use: 0 none, 1 sd:/, 2 flash:/
//   4 u8[8] Pico unique ID (flash chip ID)
//  12 u32 uptime in seconds
//  16 u32 free heap in bytes (free blocks + untouched tail)
//  20 u32 flash:/ volume size in KB, 24 u32 flash:/ free in KB
//  28 u8  sd:/ mounted (0/1), 29 u8 card type (1 SDv1, 2 SDv2, 3 SDHC/XC, 4 unknown)
//  30 u32 sd:/ volume size in KB, 34 u32 sd:/ free in KB
//  38 u8  CID manufacturer ID, 39 char[2] OEM ID, 41 char[5] product name,
//  46 u8  product revision (BCD n.m), 47 u32 serial number,
//  51 u8  manufacturing year - 2000, 52 u8 manufacturing month
//  53 u8  system clock in MHz
//  54 u8  config files: bit0 sd:/mzpico.ini, bit1 flash:/mzpico.ini,
//        bit2 sd:/mzpico.bak, bit3 flash:/mzpico.bak exist
//  55 u8  restarts since power-on (RESTART count, watchdog scratch[1])
//  56 u8  clock source: 0 not set, 1 set by the Z80 (Unicard RTCSET), 2 NTP
//  57 u32 seconds since the last NTP sync (0xFFFFFFFF = never)
//  61 u8  1 = the [clock] timezone was not understood (the default applies)
//  62 u8  core 1 stack high-water mark since the bus is served (boot's own
//        depth is in /api/heap only), 63 u8 core 0 the same since start:
//        bytes used of 4096, in 16-byte units rounded up (0xFE = 4064 or
//        more); 0xFF = the canary at the low end is gone, the stack
//        overflowed (core 1: at boot or since); 0 = not measured. Were
//        "reserved (0)" before v0.7.1; the layout
//        version stays 3 (src/core_stack.h; tests/make_stktest_mzf.py
//        prints the two bytes on the MZ-800)
// The date and time themselves: the Unicard RTCGETD/RTCGETT commands.
// Free space comes from f_getfree: on a large FAT32 card without valid
// FSInfo the first call scans the FAT (seconds); it runs under EXWAIT.
constexpr unsigned CARD_INFO_SIZE = 64;
void card_info(uint8_t out[CARD_INFO_SIZE]);

// RESTART (unicard 0x91): card_restart() only requests it, so the port
// handler answers at once; listen_loop's idle branch then runs
// card_restart_now(): flush every device (images, RAM-disk write-back,
// FatFS) - without /WAIT, the Z80 is not touching the card - count the
// restart, mark it and reboot through the watchdog. The count (CARDINFO
// offset 55) tells the Z80 when the NEW card answers: the old one keeps
// reporting the old count while it flushes. On the marked boot, image
// creation skips its EXWAIT bracket (bus.hpp boot_create_exwait).
void card_restart(void);
void card_restart_now(void);           // core 1, listen_loop idle branch; never returns
bool card_restart_marker_take(void);   // at boot: was this a RESTART boot? (clears it)

// INIDEFAULT (unicard 0x94): vol is "sd:" or "flash:". An existing
// vol/mzpico.ini becomes vol/mzpico.bak (replacing an older backup), then
// the built-in default configuration is written through f (the caller's
// FIL: no ~600-byte static). Any failure after the rename puts the old
// file back. Returns a FatFS result.
#include "ff.h"
int card_write_default_ini(const char* vol, FIL& f);
