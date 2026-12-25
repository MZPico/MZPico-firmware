# Unicard compatibility

The **Unicard** is a well-known MZ-800 expansion with an SD card file system.
MZPico speaks the same file interface, so software written for the Unicard
works with MZPico too:

- **MZIX** (uMZix) finds the card at boot and offers it as `/dev/uc0` /
  `uc1` to its `uc` tool;
- **UNIBOOT** and the **Unicard manager** load programs through it;
- MZPico's own boot menu, explorer and Settings use it as well.

Everything on `sd:/` and `flash:/` (and `cloud:/` on a Pico W) can be
opened, read, written, listed, renamed and deleted; disk images can be put
into the floppy drives and the Quick Disk.

## Using MZPico next to a real Unicard

A real Unicard always occupies ports `0x50`–`0x53`, `0xF4`–`0xF7` and
`0xD8`–`0xDB` (and `0xF8`/`0xF9`, `0xE9`–`0xEC` when its card holds a RAM
disk file) — the same ports as MZPico's file interface, Quick Disk and
floppy controller. MZPico's boot menu, explorer and Settings always use port
`0x50`, so the two cards cannot share a machine in this version: use one of
them at a time.

## The interface, for programmers

The `[pico_mgr]` device answers on two ports (default `0x50` command/status,
`0x51` data) with the Unicard repository protocol: one-byte commands,
parameters and results on the data port, a 4-byte status record. The
reference is the Unicard documentation and mz800emu's `unimgr.c`; the
design and the exact contract MZPico follows are in
[design/unicard-migration-plan.md](design/unicard-migration-plan.md).

- **Supported**: RESET, ASCII, SHASCII, STSR, STORNO, REV, REVD, FDDMOUNT
  (drives 1–4 = ids 0–3, Quick Disk = id 5; a mount lasts until the next
  reset), GETFREE, CHDIR, GETCWD, STAT, UNLINK, RENAME, MKDIR, READDIR,
  FILELIST, NEXT, OPEN, SEEK, TRUNC, SYNC, CLOSE, TELL, SIZE, INTCALLER
  (answers one 0 byte), and the clock
  commands RTCGETD / RTCGETT / RTCSETD / RTCSETT (local time; set by NTP on
  a Pico W). OPEN also accepts the built-in programs `@menu`, `@explorer`,
  `@setup`, `@basic` (read-only).
- **Answered "not implemented"**: CHMOD, UTIME, the USART and
  network commands, BOOT, GDGSYNC.
- **Identification**: `REVD` returns subtype `'M'` (0x4D) for MZPico and a
  board byte (0 Frugal, 1 Deluxe, +0x80 with WiFi); `REV` returns
  `MZPico <version> <Frugal|Deluxe>`, with ` W` appended on a Pico W
  (e.g. `MZPico v0.7.0 Deluxe W`).
- **Errors**: on an error MZPico puts its own error code into status byte 2
  (1 not implemented, 2 bad parameter, 3 overflow, 4 no file, 5 busy,
  6 file system — the FatFS code in byte 3, 7 cloud — the cloud code in
  byte 3); a real Unicard leaves 0 there.
- **Long-running commands** (cloud downloads, WiFi scans, NET joins) set
  status bit 6 (in progress); poll the status until it clears.

### MZPico extensions

| Code | Name | Purpose |
|------|------|---------|
| `0x90` | LISTVOL | List the volumes (`sd:`, `flash:`, `cloud:`) |
| `0x91` | RESTART | Restart the card (after its status has been read) |
| `0x92` | GETCONFIG | Read a section of the loaded configuration |
| `0x93` | WIFISTATUS | WiFi state, IP address, configured network, flags (bit 0: the stored password is unreadable) |
| `0x94` | INIDEFAULT | Write the default `mzpico.ini` on a volume (the old one kept as `.bak`) |
| `0x95` | INFO | Capabilities |
| `0x96` | SETSORT | Directory listing order and filter |
| `0x97` | SERVEDSUM | Checksum of the bytes served since OPEN |
| `0x98` | MOUNTS | What is in the floppy drives and the Quick Disk |
| `0x99` | SETCONFIG | Change one key (or remove a section) of `mzpico.ini` |
| `0x9A` | COPY | Copy a file on the card (also from `cloud:/`) |
| `0x9B` | CLOUDMAX | Largest cloud file that fits right now |
| `0x9C` | WIFISET | Join a network and save it |
| `0x9D` | CARDINFO | Card information (a fixed record; layout in `src/card_info.hpp`) |
| `0x9E` | WIFISCAN | Scan for networks (one record per network) |
| `0x9F` | INI | The key catalog and the parsed configuration, for Settings → Options |
| `0xA0`–`0xA9` | NET… | Multiplayer, see [design/net-extension.md](design/net-extension.md) |
| `0xB0` | AUDIOSET | Set a sound device's volume or pan at once (Settings → Sound) |
| `0xB2` | FORM | The Settings pages as rows the card composes: page list, rows, one row's details, change a row (layouts in `src/setup_form.hpp`) |

## See also

- [WiFi and cloud](cloud.md) · [Configuration → `[pico_mgr]`](configuration.md#pico_mgr--management-device)
