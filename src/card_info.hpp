#pragma once
#include <stdint.h>

// CARDINFO (unicard 0x9D): a fixed little-endian record about the card,
// for the setup program's Card page. Layout version 2 (offsets):
//   0 u8  layout version (2; 1 lacked offset 54)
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
//  55..63 reserved (0)
// Free space comes from f_getfree: on a large FAT32 card without valid
// FSInfo the first call scans the FAT (seconds); it runs under EXWAIT.
constexpr unsigned CARD_INFO_SIZE = 64;
void card_info(uint8_t out[CARD_INFO_SIZE]);

// RESTART (unicard 0x91): flush every device (images, RAM-disk write-back,
// FatFS), then a watchdog reboot ~50 ms later - the caller answers the
// Z80 first. The Z80 must not touch the card for ~1.5 s after the reply
// (the reboot reaches listen_loop in ~70-100 ms), then reloads @menu: the
// card comes back configured from mzpico.ini, the Z80 keeps running.
void card_restart(void);

// INIDEFAULT (unicard 0x94): vol is "sd:" or "flash:". An existing
// vol/mzpico.ini becomes vol/mzpico.bak (replacing an older backup), then
// the built-in default configuration is written. Returns a FatFS result.
int card_write_default_ini(const char* vol);
