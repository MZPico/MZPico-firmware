# Getting started

## The boards

| Board | What it is |
|-------|------------|
| [Frugal Board](https://github.com/MZPico/MZPico-800-Frugal-Board) | The minimal card, with an optional MicroSD slot |
| [Deluxe Board](https://github.com/MZPico/MZPico-800-Deluxe-board) | The full card: the whole address bus, a stereo sound output; fits the MZ-800's upper slot rails |

![MZPico Frugal board](../resources/MZPico-frugal-Purple16m.jpg)
![MZPico Deluxe board in the MZ-800](../resources/MZPico-deluxe-inserted.jpg)

Both take a Raspberry Pi **Pico** (2 MB flash), a **Pico W** (2 MB, WiFi) or
a 16 MB "purple" Pico clone (Frugal). Sound and the paged RAM disk need the
Deluxe board — see [board support](configuration.md#board-support).

## Firmware files

Each release has one firmware file per board / Pico combination, plus a
flash formatter:

| Board | Pico | Flash | Firmware file |
|-------|------|-------|---------------|
| Frugal | Pico | 2 MB | `mzpico_frugal_2m_<version>.uf2` |
| Frugal | Pico W (WiFi) | 2 MB | `mzpico_frugal_2m_w_<version>.uf2` |
| Frugal | purple Pico clone | 16 MB | `mzpico_frugal_16m_<version>.uf2` |
| Deluxe | Pico | 2 MB | `mzpico_deluxe_2m_<version>.uf2` |
| Deluxe | Pico W (WiFi) | 2 MB | `mzpico_deluxe_2m_w_<version>.uf2` |
| any | — | 2 MB / 16 MB | `mzpico_format_2m_<version>.uf2` / `mzpico_format_16m_<version>.uf2` (formatter) |

Use the `_w` files with a Pico W: they add WiFi, `cloud:/`, the REST API,
NTP time and NET multiplayer, at the cost of some RAM.

## Flashing

1. Hold **BOOTSEL** on the Pico while connecting it to USB.
2. Copy the `.uf2` file onto the drive that appears (`RPI-RP2`).
3. The Pico reboots with the new firmware.

From v0.9.0 on, the next versions can be installed from the SD card, without a
PC: [Setup → Card](settings.md#updating-the-firmware).

Updating the firmware never touches the files on the flash volume or the SD
card — with one exception:

> **Coming from a release older than v0.6.0 on a 2 MB Pico?** Copy the files
> off the `MZ800PICO` drive over USB **before** updating: the new firmware
> needs the flash formatted once (with `mzpico_format_2m_<version>.uf2`),
> which erases it. See
> [the flash layout change](troubleshooting.md#the-flash-shows-no-medium-after-an-update).

## Two modes: USB or MZ-800

At power-up the card decides once what it is:

- **Powered from USB with the MZ-800 off** → **USB mode**: the internal
  flash volume appears on the PC as the `MZ800PICO` drive (mass storage).
  Copy programs and images onto it, edit `mzpico.ini`, copy RAM-disk images.
  The SD card is not exported over USB — use a card reader for it.
- **Inserted in a running MZ-800** → **MZ-800 mode**: the card serves the
  machine. USB storage is off.

Switching the MZ-800 on after the card has already settled in USB mode
leaves the card unresponsive: unplug the USB cable and power the MZ-800
off and on, so the card starts again in MZ-800 mode.

## Formatting the flash

The internal flash volume (`flash:/`) holds about **1.1 MB on 2 MB Picos**
and about **15 MB on 16 MB boards**. A blank flash is formatted
automatically the first time the card is used over USB. To format it
deliberately (this **erases** `flash:/`), flash `mzpico_format_2m_<version>.uf2`
or `mzpico_format_16m_<version>.uf2`, then flash the firmware again.

Formatting writes a commented default `mzpico.ini` with every device section
present. A damaged flash volume is never reformatted automatically — over USB
it shows as "no medium".

## First boot

Insert the card and switch the MZ-800 on. The MZ-800's ROM boots the card's
SRAM boot device, which starts the [boot menu](boot-menu.md):

- `B` starts the bundled BASIC, `E` the [file explorer](explorer.md),
  `S` the [Setup](settings.md) program.
- `F`, `Q`, `C`, `M` boot from floppy, Quick Disk, cassette or enter the
  monitor (as the ROM's own boot menu).

## Where the configuration lives

`mzpico.ini` is looked up on the **SD card first** (`sd:/mzpico.ini`), then
on the internal flash (`flash:/mzpico.ini`). Keep a copy on the SD card: if
the flash volume ever fails, the card still boots.

You rarely need to edit it: **[Setup](settings.md)** (`S` in the boot
menu) changes every setting on the MZ-800 itself — WiFi, sound, the clock,
devices, images, ports. Save on its **Exit** page to keep what you changed.
Some changes, such as devices and their ports, are used only after the card
restarts: choose *Save and restart* there. The file reference, for editing on a PC, is [Configuration](configuration.md).

## Resetting the MZ-800

- One press of the MZ-800's **RESET** is a fast in-place reset of the card:
  images mounted from the explorer are unmounted (the configured ones
  stay; settings [loaded as a whole](settings.md#config) wait for the card's
  restart), RAM disks keep their contents, and the WiFi connection
  survives.
- **Two presses within a few seconds** restart the card completely. Press
  RESET once more afterwards if the menu does not appear (the card restarted
  later than the MZ-800 looked for it).
- Setup → Exit → **Restart the card** restarts it without a power
  cycle and returns to the menu — use it after changing `mzpico.ini`.

## Next

- [Boot menu](boot-menu.md) · [File explorer](explorer.md) · [Setup](settings.md)
