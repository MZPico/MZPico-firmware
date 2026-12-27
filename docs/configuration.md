# Configuration (`mzpico.ini`)

One INI file configures the card: which devices exist, their I/O ports and
which images they use, the boot menu, WiFi and the clock.

- **Where**: `sd:/mzpico.ini` first, then `flash:/mzpico.ini`. Keep a copy on
  the SD card — if the flash volume ever fails, the card still boots.
- **Default**: formatting the flash writes a commented default file with
  every device section present (see [the default file](#the-default-file));
  Setup → Config → *Load default settings* goes back to it and keeps the WiFi
  network.
- **Backup**: saving in Setup keeps the `mzpico.ini` it replaces as
  `mzpico.bak` on the same volume.
- **Moving it**: Setup → [Config](settings.md#config) switches between `sd:/`
  and `flash:/`. A file that is in the new place already becomes the
  `mzpico.bak` there, even if it is older than your settings; with none
  there, the move makes no new backup, and a `mzpico.bak` already there
  stays. The file you leave stays on
  `flash:/` as it is, or becomes `sd:/mzpico.bak`.
- **Editing**: on a PC (USB mode or an SD card reader), or on the MZ-800 with
  [Setup → Devices → All settings](settings.md#all-settings). Changes take effect at the next
  card start (power-up or Setup → Exit → *Save and restart*).

## General rules

- A section that exists **switches its device on** (unless it contains
  `enabled=false`); a device without a section is off.
- Several devices of one type are allowed: the section name is the type plus
  digits — `[fdc]`, `[fdc2]`, `[qd2]`. (Device type names never end in a
  digit, so `[ctc700]` would be a `ctc`.) Each needs its own, non-overlapping
  ports (`base_port`).
- Instead of `base_port`, explicit `read_ports=` / `write_ports=` lists may
  be given (comma-separated, decimal or `0x` hex). Their length must match
  the device's port count exactly, or **boot halts**.
- Files are named `sd:/path` or `flash:/path`. The built-in programs
  `@menu`, `@explorer`, `@setup` and `@basic` can be started from `[menu]`
  entries; the SRAM boot card accepts `@menu` and `@explorer`.
- Sections of unknown types are ignored. A device the board cannot support,
  or whose buffers do not fit in RAM, is **skipped at boot**; the machine
  boots without it. One `mzpico.ini` can therefore be shared between boards.
- Comments start with `;` or `#`. Values containing `;`, `#` or quotes are
  written in double quotes (Setup does this for you).
- Most other configuration mistakes (a malformed file, wrong port-list
  length) **halt** the card at boot: a dead-looking card is often an ini
  mistake — see [Troubleshooting](troubleshooting.md).

## Board support

| Device | Frugal | Deluxe |
|--------|:------:|:------:|
| `sramdisk`, `qd`, `fdc`, `pico_rd`, `pico_mgr` | ✓ | ✓ |
| `ramdisk`, `psg`, `ctc` | — | ✓ |
| `[cloud]` (WiFi) | Pico W | Pico W |
| `[clock]` | ✓ | ✓ |

`psg` and `ctc` need the Deluxe board's sound output; `ramdisk` needs the
Deluxe board's full address bus — use `pico_rd` for a RAM disk on Frugal.

## Keys common to every device

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `enabled` | on/off | `true` | Device switched on |
| `base_port` | port | per device | First I/O port (hex, e.g. `0xd8`) |
| `read_ports` | list | — | Explicit read port list (advanced) |
| `write_ports` | list | — | Explicit write port list (advanced) |

Default ports:

| Device | Default `base_port` |
|--------|---------------------|
| `sramdisk` | `0xf8` |
| `qd` | `0xf4` |
| `fdc` | `0xd8` |
| `pico_rd` | `0x45` |
| `pico_mgr` | `0x50` |
| `psg` | `0xf2` |
| `ramdisk` | `0xe9` (its reset port stays at `0xf8`) |
| `ctc` | fixed system addresses (`base_port` does not apply) |

On/off values: the first letter decides — `y`, `t`, `1` mean on, `n`, `f`,
`0` mean off; anything else (including `off`) keeps the default.

## Sections

What each device emulates is described in [Devices](devices.md).

### `[menu]` — boot menu entries

`key_<letter or digit>=<text>|<what to start>`, see [Boot menu](boot-menu.md#your-own-entries).

```ini
[menu]
key_b=Basic|@basic
key_e=Explorer|@explorer
key_p=CP/M|sd:/cpm.dsk
```

### `[sramdisk]` — SRAM boot card

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `image` | path | `@menu` | Boot image: an `.MZF` file, `@menu` or `@explorer` |
| `allow_boot` | on/off | `true` | Answer the ROM's SRAM card probe. Off: no boot at start and no monitor `EB`/`ES` — the menu and Setup are out of reach |
| `read_only` | on/off | `true` | Write protected. Counts only with `in_ram=true`; otherwise the card is read only |
| `in_ram` | on/off | `false` | Copy `@menu`/`@explorer` into RAM (costs its length: 12 KB / 22 KB); needed for a writable card. Ignored for an image file |
| `size` | number | `0` | Not used while the card has an image: the card is as long as the image |

See [Devices](devices.md#sram-boot-card); Setup has a row for each on
the SRAM card's [Devices sub-page](settings.md#the-sram-cards-own-rows).

### `[fdc]` — floppy controller

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `image_disk1` … `image_disk4` | path | — | Drive 1–4: a `.DSK` image or a directory |
| `fs_disk1` … `fs_disk4` | `auto` / `basic` / `cpm` | `auto` | Format a directory is served as (`auto`: `.mzf` inside → `basic`) |
| `write_protected` | on/off | `false` | Default for all four drives |
| `write_protected1` … `write_protected4` | on/off | — | Per-drive override |

### `[qd]` — Quick Disk

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `image` | path | — | An `.MZQ` image or a directory of `.mzf` files |
| `write_protected` | on/off | `false` | Write protected |

### `[ramdisk]` — paged RAM disk *(Deluxe)*

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `image` | path | — | Backing file; none = volatile RAM |
| `size` | size | `65536` | Bytes, `K`/`M` accepted (`512K`, `1M`), whole 64 KB pages; **131072 or more for page switching**. With `mode=cow`: the image's size |
| `read_only` | on/off | `false` | Write protected |
| `mode` | `auto` / `file` / `ram` / `cow` | `auto` | Only `cow` changes anything: the fast flash-image mode, see [COW RAM disk](ramdisk-cow.md). Otherwise the disk is the `image` file if one is set, else RAM |
| `cow_pool`, `learn`, `learn_*` | | | `mode=cow` only, see [below](#modecow-keys) |

### `[pico_rd]` — PicoRD RAM disk

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `image` | path | — | Backing file; none = volatile RAM |
| `size` | size | `65536` | Bytes, `K`/`M` accepted. With an `image` and no `size`: the file's size (an empty image file without `size` skips the device) |
| `read_only` | on/off | `false` | Write protected |
| `mode` | `auto` / `file` / `ram` / `cow` | `auto` | As for `[ramdisk]`: only `cow` changes anything |
| `cow_pool`, `learn`, `learn_*` | | | `mode=cow` only, see below |

#### `mode=cow` keys

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `cow_pool` | 1–255 | `72` | RAM pool in KB (1 KB blocks) |
| `learn` | `auto` / `true` / `false` / `frozen` | `auto` = on | Write changes back into the image; `false` keeps a prepared image untouched, `frozen` stops learning |
| `learn_converge` | 1–1000 | `2` | Sessions without write-back until the image counts as learned |
| `learn_freeze_after` | 0–1000 | `0` | Freeze after N sessions that still write back (`0` = never) |
| `learn_batch` | 1–32 | `4` | Blocks written back per stall |
| `learn_reserve` | 0–255 | `0` | Pool slots kept free ahead of need |
| `learn_cap` | 0–1048576 | `1024` | Wear cap: blocks written back per hour |
| `learn_sync` | 1–4096 | `64` | Blocks between flash map syncs |
| `learn_sync_ms` | 100–600000 | `2000` | Quiet time (ms) before a sync |

### `[pico_mgr]` — management device

Required by the boot menu, explorer and Setup: the Unicard-compatible file
API on ports `0x50`/`0x51` (see [Unicard compatibility](unicard.md)). Only
the common keys. Keep `base_port` at `0x50`: the menu, explorer and
Setup always use that port.

### `[psg]` — SN76489 sound *(Deluxe)*

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `volume` | 0–100 | `20` | Volume |
| `tone0_pan` | 0–100 | `20` | Tone 1 stereo position (0 = left, 100 = right) |
| `tone1_pan` | 0–100 | `80` | Tone 2 stereo position |
| `tone2_pan` | 0–100 | `40` | Tone 3 stereo position |
| `noise_pan` | 0–100 | `60` | Noise stereo position |

### `[ctc]` — 8253 beeper *(Deluxe)*

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `volume` | 0–100 | `20` | Volume (matches the PSG default) |
| `pan` | 0–100 | `50` | Stereo position |

Only `enabled` of the common keys applies (fixed system addresses).

### `[cloud]` — WiFi *(Pico W)*

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `wifi_ssid` | text | — | Network name |
| `wifi_password` | text | — | Password in plain text; none = open network. Replaced by the next key when Setup is opened |
| `wifi_password_enc` | `v1:…` | — | The password scrambled for this card, written by Setup ([details](cloud.md#the-password-in-mzpicoini)). Not to be typed by hand; a non-empty `wifi_password` wins over it |
| `net_relay` | text | `api.mzpico.com` | NET multiplayer relay host |
| `net_port` | 1–65535 | `80` | NET relay port |

Setup → WiFi sets the network and its password for you. For an open
network leave both password keys out. A `wifi_password_enc` value only works
on the card that wrote it: after moving the SD card to another MZPico, enter
the password again.

### `[clock]`

| Key | Type | Default | Meaning |
|-----|------|---------|---------|
| `timezone` | text | `CET-1CEST,M3.5.0,M10.5.0/3` | Time zone as a POSIX TZ string (the default is Central Europe with EU summer time); a zone the card cannot read falls back to the default |
| `ntp_server` | text | `pool.ntp.org` | NTP server *(Pico W)*; `off` disables NTP |

Setup → Clock picks the zone from a list. A section on every board; in the
section list it is described as "Date and time".

## The default file

Formatting the flash and *Load default settings* use this file (comments
shortened here):

```ini
[menu]
key_b=Basic|@basic
key_e=Explorer|@explorer
;key_1=My game|sd:/games/game.mzf

[sramdisk]
;image=sd:/program.mzf

[pico_rd]
image=flash:/pico_rd.img
size=65536

[pico_mgr]

[fdc]
;image_disk1=sd:/disk1.dsk
;image_disk2=sd:/floppy_dir
;fs_disk2=basic
;write_protected=true

[qd]
;image=sd:/image.mzq
;write_protected=true

; ---- Sound: Deluxe board only (skipped on Frugal) ----
[psg]
;volume=20

[ctc]
;volume=20

; ---- Optional (not enabled by default) ----
;[ramdisk]
;image=sd:/ramdisk.img
;size=131072
;image=flash:/ramdisk.img
;mode=cow
;cow_pool=72
;learn=false

;[cloud]
;wifi_ssid=MyNetwork
;wifi_password=secret
```

`pico_rd` is file-backed by default: it costs almost no RAM (a RAM-backed
64 KB disk plus the default device set does not fit the Pico W heap) and
survives power-off.

## A complete example

```ini
[menu]
key_b=Basic|@basic
key_e=Explorer|@explorer
key_y=Flappy|flash:/flappy.mzf
key_p=CP/M|sd:/cpm_boot.dsk

[sramdisk]
image=@menu

[pico_rd]
image=flash:/pico_rd.img
size=65536

[pico_mgr]

[fdc]
image_disk1=sd:/cpm_boot.dsk   ; bootable extended-DSK image
image_disk2=sd:/cpm_files      ; directory served as a LEC CP/M data disk
fs_disk2=cpm
image_disk3=sd:/basic_files    ; directory served as a Disk BASIC disk
fs_disk3=basic
;write_protected1=true

[qd]
image=sd:/qd_files             ; directory of .mzf files

[psg]
volume=20
tone0_pan=20

[ctc]
volume=20

[ramdisk]                      ; Deluxe only
image=flash:/POP800RD.IMG
mode=cow
size=512K

[cloud]
wifi_ssid=MyWiFiNetwork
wifi_password=MyPassword

[clock]
timezone=CET-1CEST,M3.5.0,M10.5.0/3
```

## RAM budget

The Pico's RAM is shared between the firmware and the devices' buffers.
The 16 MB flash build and the Pico W WiFi stack each take a substantial extra
share, leaving less for devices.

- **Costly**: a `pico_rd` without an image file and a `[ramdisk]` allocate
  their whole `size` in RAM (page switching needs two pages or more); a
  `mode=cow` disk its `cow_pool` plus about 6 bytes per KB of disk;
  `sramdisk in_ram=true` its image size.
- **Cheap**: file-backed images (any size); `ctc` ≈ 7 KB, `psg` ≈ 1 KB.

If a device does not fit, **boot continues without it** — it is simply
missing (e.g. from the explorer's device list). Prefer file-backed images or
smaller sizes; large RAM-backed configurations fit best on the 2 MB non-W
builds.

## See also

- [Setup](settings.md) (edit all of this on the MZ-800) · [Devices](devices.md) · [Troubleshooting](troubleshooting.md)
