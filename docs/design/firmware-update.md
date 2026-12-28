# Firmware update from the SD card

Issue [#62](https://github.com/MZPico/MZPico-firmware/issues/62). For users:
[Setup → Card](../settings.md#updating-the-firmware).

| Part | File |
|------|------|
| What an image says about itself | `src/fw_mark.*` |
| Is this file a complete firmware for this board? | `src/fw_image.*` |
| The file being checked, a piece per call; the job for the installer | `src/fw_session.*`, `src/fw_lba.*` |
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

There are no signatures yet
([#63](https://github.com/MZPico/MZPico-firmware/issues/63)); every file counts
as unsigned and Setup says so.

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
- The SD reader itself and the timing are only tested on hardware.
