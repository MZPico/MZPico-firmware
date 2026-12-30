# Unicard compatibility

The **Unicard** is a well-known MZ-800 expansion with an SD card file system.
MZPico speaks the same file interface, so software written for the Unicard
works with MZPico too:

- **MZIX** (uMZix) finds the card at boot and offers it as `/dev/uc0` /
  `uc1` to its `uc` tool;
- **UNIBOOT** and the **Unicard manager** load programs through it;
- MZPico's own boot menu, explorer and Setup use it as well.

Everything on `sd:/` and `flash:/` (and `cloud:/` on a Pico W) can be
opened, read, written, listed, renamed and deleted; disk images can be put
into the floppy drives and the Quick Disk.

## Using MZPico next to a real Unicard

A real Unicard always occupies ports `0x50`–`0x53`, `0xF4`–`0xF7` and
`0xD8`–`0xDB` (and `0xF8`/`0xF9`, `0xE9`–`0xEC` when its card holds a RAM
disk file) — the same ports as MZPico's file interface, Quick Disk and
floppy controller. MZPico's boot menu, explorer and Setup always use port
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
  6 file system — the FatFS code in byte 3, or 20 = `flash:/` is full,
  21 = `sd:/` is full, 7 cloud — the cloud code in
  byte 3, 8 Setup is open in a browser — what changes the configuration is
  refused meanwhile); a real Unicard leaves 0 there.
- **Long-running commands** (cloud downloads, WiFi scans, NET joins) set
  status bit 6 (in progress); poll the status until it clears.

### MZPico extensions

| Code | Name | Purpose |
|------|------|---------|
| `0x90` | LISTVOL | List the volumes (`sd:`, `flash:`, `cloud:`) |
| `0x91` | RESTART | Restart the card (after its status has been read) |
| `0x92` | GETCONFIG | Read a section of the loaded configuration |
| `0x93` | WIFISTATUS | WiFi state, IP address, configured network, flags (bit 0: the stored password is unreadable) |
| `0x95` | INFO | Capabilities |
| `0x96` | SETSORT | Directory listing order and filter |
| `0x97` | SERVEDSUM | Checksum of the bytes served since OPEN |
| `0x98` | MOUNTS | What is in the floppy drives and the Quick Disk |
| `0x99` | SETCONFIG | Change one key (or remove a section) of `mzpico.ini` (`mzpico.bak` is not touched); while Setup runs, of its [draft](#the-draft) |
| `0x9A` | COPY | Copy a file on the card (also from `cloud:/`) |
| `0x9B` | CLOUDMAX | Largest cloud file that fits right now |
| `0x9C` | WIFISET | Join a network and save it (while Setup runs: into its [draft](#the-draft)) |
| `0x9D` | CARDINFO | Card information (a fixed record; layout in `src/card_info.hpp`) |
| `0x9E` | WIFISCAN | Scan for networks (one record per network) |
| `0x9F` | INI | The key catalog and the parsed configuration, for the key editors of Setup |
| `0xA0`–`0xA9` | NET… | Multiplayer, see [design/net-extension.md](design/net-extension.md) |
| `0xB0` | AUDIOSET | Set a sound device's volume or pan at once (Setup → Sound) |
| `0xB2` | FORM | The Setup pages as rows the card composes: page list, rows, one row's details, change a row, save, discard (layouts in `src/setup_form.hpp`) |
| `0xB3` | INICHECK | Check the `mzpico.ini` the next start will load (see below) |
| `0xB4` | IDLE | "Anything to do?" from a program waiting for a key: the card runs one slice of work for the web interface inside it. Output: the WiFi state (as the first byte of WIFISTATUS), a flags byte (0) |

#### The draft

`FORM` op 0 (PAGES) opens a **draft** of `mzpico.ini`: the setup program sends
it once, at its start. From then on SETCONFIG, WIFISET and FORM's SET change
a copy in memory, and FORM, INI and INICHECK read it. A client that never
sends PAGES never has a draft: its SETCONFIG and WIFISET write the file at
once.

| FORM op | Parameters | Does |
|---------|------------|------|
| 5 SAVE | – | Writes the draft to `mzpico.ini` in one go: a temporary file, then `mzpico.ini` becomes `mzpico.bak` and the temporary file `mzpico.ini`. If a step fails the card tries to undo it; the draft stays and SAVE can be sent again. If the last rename fails and the way back too, there is no `mzpico.ini` until a SAVE works: the complete old file is `mzpico.bak`. FatFS codes of its own in status byte 3: 20 `flash:/` is full, 21 `sd:/` is full, 22 the file is on `flash:/` but `sd:/mzpico.ini` could not be renamed, so it stays in use |
| 6 DISCARD | n = 0, or 1 when the program is left | Drops the draft and takes back what it changed at once (sound levels, drives, time zone, WiFi). n = 1 also closes the draft |

- After SETCONFIG, WIFISET, SAVE and DISCARD without an error, status bytes 2
  and 3 say which pages hold unsaved changes: bit 0 of byte 2 is the first
  page of the PAGES list, bit 0 of byte 3 the ninth; 0 = nothing is unsaved.
  The header record of ROWS has the same in byte 3 (pages 1-8) and in the
  high half of the page flags (pages 9-12). Line ends, spacing, comments, the
  order of keys (except in `[menu]`) and defaults that are spelled out do not
  count as a change.
- A change that needs several keys is made as a whole or refused.
- The page "Config" changes the draft with FORM's SET like any other: key
  `place` switches the volume SAVE writes to, `previous` loads `mzpico.bak`,
  `default` the built-in file with the WiFi network of the current one. A
  change of place alone is an unsaved change too. What is loaded does not act
  before a restart.
- WIFISET with a draft: an error means that nothing happened, the card is
  still on its old network.
- GETCONFIG serves the saved configuration.
- SAVE and DISCARD without a draft are answered with error 2.
- A Z80 reset and the RESET command drop the draft, like DISCARD with n = 1.

#### INICHECK (`0xB3`)

Test-parses the `mzpico.ini` the **next** start will load — `sd:/mzpico.ini`
if it is there and readable, else `flash:/mzpico.ini`, read from the card at
that moment, with the unsaved changes of a [draft](#the-draft) — and lists what is wrong with it. Nothing is created and no
running device is touched. No parameters; the answer is a stream like
READDIR's: while status bit 2 is set, read one 96-byte record from the data
port and ask for the status again (STSR). No record means the configuration
is fine. Busy (error 5) while a file is open.

| Offset | Size | Content |
|--------|------|---------|
| 0 | 1 | Severity: 1 warning (something is skipped or ignored), 2 error (the card will not start, or the menu is lost) |
| 1 | 1 | Code (below) |
| 2 | 16 | Section name, NUL-padded (may be empty) |
| 18 | 20 | Key name, NUL-padded (may be empty; the file name for codes 1 and 21) |
| 38 | 29 | Text, first line: at most 28 characters and a NUL |
| 67 | 29 | Text, second line |

Errors come first; at most 16 records, the last one then says how many
problems are not shown.

| Code | Severity | Meaning |
|------|----------|---------|
| 1 | error | A line that is not `key=value` (or is too long): the whole file is refused; the text says whether `flash:/mzpico.ini` takes over |
| 2 | error | No usable `mzpico.ini` at all |
| 3 | error | `read_ports` / `write_ports` with the wrong number of ports |
| 4 | error | No running `[pico_mgr]`: no menu, no Setup |
| 5 | warning | `[sramdisk]` with an empty `image=`: the default, `@menu`, is used |
| 10 | warning | Section of an unknown device type |
| 11 | warning | Device this board cannot run |
| 12 | warning | A port number that is not a number, above `0xFF`, wrapping past `0xFF`, or ignored |
| 13 | warning | Third device on one port: it is not connected there (error for `pico_mgr`). A device that boot skips holds no port |
| 14 | warning | Two devices on one port: only the first answers reads, both get writes (error for `pico_mgr`) |
| 15 | warning | The device's buffers will not, or may not, fit in RAM. For the first `[pico_rd]` and `[ramdisk]` this is the verdict of the Setup page *RAM disks* (measured heap), for the rest an estimate, see [RAM budget](configuration.md#ram-budget) |
| 16 | warning | An image that cannot be used (not found, its folder or volume missing) |
| 17 | warning | A value the firmware does not understand |
| 18 | warning | A key the firmware does not read |
| 19 | warning | No `[sramdisk]` answers the boot probe: the menu will not start by itself |
| 20 | warning | `mode=cow` that cannot start |
| 21 | warning | The list is cut, or the file is above 16 KB and was not checked |

## See also

- [WiFi and cloud](cloud.md) · [Configuration → `[pico_mgr]`](configuration.md#pico_mgr--management-device)
