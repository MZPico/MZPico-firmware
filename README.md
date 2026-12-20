# MZPico Firmware

**MZPico** is a Raspberry Pi Pico based expansion card for the **Sharp MZ-800**.
It plugs into an expansion slot and emulates the machine's storage devices —
floppy controller, Quick Disk, RAM disks, the SRAM boot card — and, on the
Deluxe board, its sound chips, all from files on an SD card or the Pico's
flash. This repository contains the card's firmware.

![MZPico boards](resources/MZPico-all.jpg)

| Board | Notes |
|-------|-------|
| [Frugal Board](https://github.com/MZPico/MZPico-800-Frugal-Board) | Minimal build, optional MicroSD slot, 8-bit port addressing |
| [Deluxe Board](https://github.com/MZPico/MZPico-800-Deluxe-board) | Level shifters, full 16-bit I/O addressing, I2S sound card, fits the upper slot rails |

## Features

- **Runs MZ-800 software from files**: `.MZF` programs, `.DSK` floppy images,
  `.MZQ` Quick Disk images — or plain directories served as floppies (Disk
  BASIC or CP/M) and Quick Disks, writable.
- **Storage emulation**: WD1793 floppy controller (4 drives), MZ-1F11 Quick
  Disk, SRAM boot card, MZ-1R18-style paged RAM disk, PicoRD RAM disk — with
  a fast copy-on-write mode backed by a flash image.
- **Sound** *(Deluxe)*: SN76489 PSG and the 8253 beeper rendered in stereo
  to the on-board I2S sound card.
- **Boot menu, file explorer and Settings** on the MZ-800 itself: launch
  programs, mount images into any drive, edit every setting, pick a WiFi
  network, adjust volume and stereo pan with sliders.
- **WiFi** *(Pico W)*: `cloud:/` file storage, a REST API, NTP time, and
  the NET multiplayer link.
- **Unicard-compatible file API**, so Unicard software (MZIX, UNIBOOT, the
  Unicard manager) works with MZPico.
- **One INI file** (`mzpico.ini`) configures everything; firmware updates by
  drag-and-drop (UF2) never touch your files.

![The MZPico boot menu](resources/screenshots/menu.png)

## Quick start

Flash the firmware file for your board, copy your MZ-800 programs onto an
SD card, plug the card into the switched-off MZ-800 and power on: the MZPico
boot menu appears. On a Pico W, set up WiFi in Settings (`S`).
**→ [Quick start, step by step](docs/quick-start.md)**

## Documentation

**Start here**

- [Quick start](docs/quick-start.md) — the necessary steps, one screen
- [Getting started](docs/getting-started.md) — firmware files, flashing, USB mode, formatting, first boot

**Everyday use**

- [Boot menu](docs/boot-menu.md) — the start screen, your own menu entries
- [File explorer](docs/explorer.md) — browse, launch, mount disks, manage files
- [Common setups](docs/recipes.md) — a game collection, CP/M, a big RAM disk

**Setting up the card**

- [Settings](docs/settings.md) — the setup program: WiFi, sound, date and time, every option, restart

**Devices and features**

- [Devices](docs/devices.md) — floppy drives, Quick Disk, SRAM boot card, RAM disks, sound
- [COW RAM disk](docs/ramdisk-cow.md) — large, fast RAM disks from the internal flash
- [WiFi and cloud](docs/cloud.md) — `cloud:/`, the REST API, network time, NET multiplayer

**Reference**

- [Configuration](docs/configuration.md) — every `mzpico.ini` section and key
- [Unicard compatibility](docs/unicard.md) — the file interface and the MZPico extensions
- [Troubleshooting](docs/troubleshooting.md) — boot problems, recovery, known limitations
- [Release notes](CHANGELOG.md)

**Developers**

- [Building from source](docs/building.md) — toolchain, build options, host tests
- [Design notes](docs/design/README.md) — internals and protocol design documents

## Credits

The firmware uses code, libraries, or ideas from these excellent projects:

- A8PicoCart https://github.com/robinhedwards/A8PicoCart
- Sharp MZ-800 Emulator by Chaky https://sourceforge.net/projects/mz800emu/
- Sharp MZ-800 Unicard https://sourceforge.net/projects/unicardmk3/
- Atari ST SidecarTridge https://github.com/sidecartridge/atarist-sidecart-raspberry-pico
- no-OS-FatFS-SD-SDIO-SPI-RPi-Pico https://github.com/carlk3/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
- Iniparser https://gitlab.com/iniparser/iniparser
- Raspberry Pico SDK https://github.com/raspberrypi/pico-sdk

License: see [LICENSE](LICENSE).
