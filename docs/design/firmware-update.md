# Firmware update

From the SD card (issue [#62](https://github.com/MZPico/MZPico-firmware/issues/62))
and over the air ([#63](https://github.com/MZPico/MZPico-firmware/issues/63)). For users:
[Setup → Card](../settings.md#updating-the-firmware).

| Part | File |
|------|------|
| What an image says about itself | `src/fw_mark.*` |
| Is this file a complete firmware for this board? | `src/fw_image.*` |
| The file being checked, a piece per call; the job for the installer | `src/fw_session.*`, `src/fw_lba.*` |
| The signature | `src/fw_sign.*`, `src/fw_keys.inc`, `scripts/fw_sign.py`, `src/fw_mbedtls.h` |
| The latest version and its file from the server | `src/fw_fetch.*`, `cloud_submit_raw()` in `src/cloud_fs.cpp`; the server: mz-catalog, `workers/api-shim/firmware.js` |
| Setup's page `update` | `src/setup_page_update.*`, `src/mz_devices/unicard_update.cpp`, `fw_install()` in the manager's `setup.c` |
| Replacing the firmware | `src/fw_install.*` (the order), `src/fw_update.*` (the hardware) |

## The mark

`fw_mark`: magic, board, flash size, Pico W or not, where `flash:/` starts,
version. It is aligned to a flash page, so it is the start of a UF2 block's
payload. All of it has to match the running card, so an update can neither
install the wrong variant nor move `flash:/`. Releases before v0.9.0 have none
and are refused. New fields go to the end; later firmware must keep reading
this one's.

## The check

The file is read through FatFS, 64 KB per `FORM SET` (the Z80 stands still
during a call), and the Z80 repeats the SET with the value `+` while the answer
is `RES_MORE`. Checked: every block's UF2 frame, number and address, the RP2040
family, the size against `MZPICO_FS_BASE`, the boot ROM's checksum of the second
stage, the vector table, the mark. Kept: the CRC-32 of the payloads and the list
of SD card blocks the file occupies (up to 256 pieces).

## Signatures

ECDSA P-256 over the SHA-256 of the image: all payloads in order, with the 64
bytes of `FwMark::sig` as zeros. The signature lies in that field, so a signed
file is an ordinary UF2 of the same size, for the boot ROM, picotool and every
earlier check. The hash covers the mark: board and version are signed too.

The check uses the SDK's mbedtls, ten of its files with a configuration of their
own (~19 KB of flash with the download). It takes about 0.4 s a key, in steps of
~50 ms: the Z80 stands still meanwhile, and its memory is not refreshed.

| | SD card | Downloaded |
|---|---|---|
| good | installed | installed, if it is the version offered |
| none | installed after a warning | refused, deleted |
| wrong | installed after a stronger warning | refused, deleted |

A file on the SD card was put there by the user, who may build their own
firmware. A downloaded one came over plain HTTP and is only as good as its
signature. The version has to be the offered one, which has to be newer than the
running one: else the way in could offer v1.0.0 and deliver an old release with
a known fault, correctly signed.

### The keys

`src/fw_keys.inc` holds the public halves; a signature by any of them is good.
It is meant for two keys:

- the **release key**: its private half is the repository secret `FW_SIGN_KEY`,
  used by `tag_release.yml` and nothing else;
- the **spare**: its private half is kept offline, in no repository and on no
  server.

Setting it up, once, on a PC of the maintainer's:

```
python3 scripts/fw_sign.py keygen release.pem      # prints a line for src/fw_keys.inc
python3 scripts/fw_sign.py keygen spare.pem        # ... and another one
gh secret set FW_SIGN_KEY < release.pem
```

Both lines go into `src/fw_keys.inc`; `spare.pem` goes onto something offline,
better two, and both files are deleted from the PC. The secret cannot be read
back: keep `release.pem` with the spare.

| | |
|---|---|
| The release key is lost | Sign the next release with the spare. It carries a new pair of keys |
| The release key has leaked | The same, at once, and without the leaked key in `fw_keys.inc`. Cards that have not updated still trust it: there is no way to revoke it from here. Whoever has it also needs to get between a card and `api.mzpico.com` |
| Both are lost | New keys; every card has to be updated once from the SD card or over USB |

A card can only be updated over the air to a release signed by a key its own
firmware holds. So keys have to be in the first release with this feature, and
a key is dropped only in a release after the one that brought its successor.

While `fw_keys.inc` is empty, the release workflow signs nothing and Setup
offers no download (*Latest* still works).

## Over the air

```
GET /firmware/latest?board=deluxe_2m_w                  -> "v0.9.0 1757696\n"
GET /firmware/file?board=...&version=v0.9.0&from=0&len=16384   -> those bytes
```

Core 1 asks for a piece, core 0 gets it into a buffer (16 KB, down to 4 KB when
memory is short), core 1 writes it to `sd:/mzpico-update.tmp` and asks for the
next. No stream crosses the cores. An answer that is missing or has the wrong
length is asked for again; after 30 s without a new piece it is given up. The
complete file goes through the same check as a picked one, with the version
offered as a condition, and only then gets the name `sd:/mzpico-update.uf2`: the
file picker never shows a download that was not checked.

The Z80 repeats its `FORM SET` as for the check, so no command waits for the
network. `""` for a SET at work (ESC) stops it. A request that is on its way when
it is stopped keeps its buffer until it ends (`Fetch::orphan_`; the next command after that
frees it); a Z80 reset does
the same, and leaves the unfinished file for the next download to replace.

`cloud_submit_*` has two users now, the Unicard device's `cloud:/` and this one:
a request is refused while core 0 is at another.

### Trying it out

Without a release and without the real keys:

```
python3 scripts/fw_sign.py keygen test.pem > test.inc
cmake -S . -B build-ota -DBOARD=DELUXE -DFLASH_SIZE=2M -DUSE_PICO_W=ON -DVERSION=v0.8.9 \
      -DFW_KEYS=$PWD/test.inc -DFW_SERVER=192.168.1.10:8080
cmake --build build-ota -j4
```

Install that build, make another with `-DVERSION=v0.9.0`, sign it
(`fw_sign.py sign --keys test.inc --key test.pem ...uf2`) and serve its directory
with `python3 tests/fw_update/server.py DIRECTORY 8080`. CMake warns that these
are test builds; neither option belongs into a release.

## The installation

*Install* arms the job, and the `RESTART` command that follows ends in
`card_restart_now()`, which runs it after flushing every device. `listen_loop`
is not involved. Core 0 is parked with the multicore lockout, interrupts and DMA
are off, and nothing returns: whatever happens, the card reboots. The job is
disarmed by any other `FORM` command, so a `RESTART` that failed leaves nothing
behind. If RESET was pressed just then, core 0 is in the escape hatch with an 8 s
watchdog running: nothing is installed then, the card only restarts.

FatFS and the SD driver are in the flash that is being erased. `fw_update.cpp`
therefore reads single blocks (CMD17) itself, with the SPI settings and the card
state the driver left. The order:

1. **The whole file is read once with that reader** and compared with the
   checksum of the check. A reader that does not get along with a card, a file
   that changed: nothing was touched, the old firmware starts again.
2. The first flash page is overwritten with zeros, then everything is erased.
3. All sectors but the first are written and compared; the checksum of the
   complete image is verified.
4. The first sector follows, its first page last.

Between 2 and the end of 4 the boot ROM finds no valid second stage and starts
USB mode, so the card can be recovered from a PC. A second copy of the firmware
does not fit on a 2 MB board with a Pico W image.

The result is kept in watchdog scratch 3 for the Card page, until the next plain
restart or power-off.

## Rules

- Code reached from `install_and_reboot()` is `FWUP_RAM`: no libc, no constant
  tables, no `switch` that becomes one. `scripts/fw_install_check.py` walks the
  built image and fails the build otherwise.
- Any change of the order has to survive `tests/fw_update/run.sh`, which cuts
  the power before, in and after every operation.
- New fields of `FwMark` go behind `sig`; `scripts/fw_sign.py` knows its offset.
- The SD reader, the timing and the network part (`cloud_raw()`) are only tested
  on hardware.
