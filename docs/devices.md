# Devices

The card pretends to be several pieces of MZ-800 hardware at once. This page
explains what each one does and how to set it up.

| Device | What the MZ-800 sees |
|--------|----------------------|
| [Floppy drives](#floppy-drives) (`fdc`) | The MZ-800 floppy controller with four drives |
| [Quick Disk](#quick-disk) (`qd`) | The MZ-1F11 Quick Disk drive |
| [SRAM boot card](#sram-boot-card) (`sramdisk`) | A battery SRAM card the ROM boots from — it starts the boot menu |
| [PicoRD RAM disk](#picord-ram-disk) (`pico_rd`) | MZPico's own RAM disk; BASIC supports it out of the box |
| [Paged RAM disk](#paged-ram-disk) (`ramdisk`) | An MZ-1R18-style RAM disk *(Deluxe)* |
| [Sound](#sound) (`psg`, `ctc`) | The SN76489 sound chip and the beeper *(Deluxe)* |
| Management device (`pico_mgr`) | The file system access the menu, explorer and Setup use ([Unicard compatibility](unicard.md)) |

## How to change a device

Setup's **Devices** page lists every device with its state and port
([Setup → Devices](settings.md#devices)):

1. Press `S` in the boot menu, go down to **Devices**, press `CR`.
2. Pick the device and press `CR`: switch it on or off, or move it to other
   I/O ports (a port another device already uses is refused).
3. **All its settings...** has every other key: pick one, press `CR`, change
   it, `CR` again.
4. `ESC` back to the page list, go to **Exit**, choose **Save and restart**.

A second device of a type is added with Devices → **All settings
(expert)...** → **Add a section…**
([All settings](settings.md#all-settings)).
(Or edit `mzpico.ini` on a PC — all keys are in [Configuration](configuration.md).)

Images can live on `sd:/` or `flash:/`. For disks you write to often, prefer
the SD card: writing to the internal flash is several times slower.

## Floppy drives

### Play a disk now

In the [file explorer](explorer.md), select a `.DSK` and press `CR`: it is
mounted into drive 1 and booted. `F3` (mount manager) puts an image into
any of the four drives without booting. These mounts last until the next
reset.

### Keep a disk in a drive

In **[Setup → Drives](settings.md#drives)**, open a drive and pick the
image: it is in the drive at once. **Exit → Save and exit** keeps it there
(`image_disk1` … `image_disk4` of `[fdc]`). `F` in the boot menu boots
drive 1.

- Only *extended* DSK images are supported — the common format of MZ-800
  disk images. The older standard DSK variant is not.
- Reading, writing and formatting all work. Formatting can make a fresh disk
  from nothing: name a file that does not exist yet as the drive's image, and
  format it from the MZ-800.
- **Write protection**: `write_protected` protects all four drives,
  `write_protected1` … `write_protected4` each one. A read-only image file is
  protected too.

### Use a directory as a floppy

A drive can show the files of a directory as a disk — handy for moving files
between the PC and the MZ-800. Set the drive's image to the directory, and
optionally its format with `fs_disk1` … `fs_disk4`:

- `basic` — a Sharp Disk BASIC disk (320 KB): the directory's `.mzf` files
  are its files (up to 63).
- `cpm` — an LEC CP/M 2.2 data disk (720 KB): every file of the directory,
  under 8.3 names, up to 128 directory entries (a file larger than 16 KB
  takes more than one entry).

Without a format setting, a directory with `.mzf` files becomes `basic`, any
other `cpm`. You can also mount a directory with the explorer's `F3`. A
directory can be mounted on only one drive at a time.

The disk is fully writable: files saved by BASIC or copied under CP/M appear
as real files in the directory, deletes and renames are mirrored, and
**formatting the disk deletes all its files**. It reports only as much free
space as the card really has.

Limits: a directory disk cannot be booted (boot from an image and use the
directory as a data disk); BASIC's BRD random-access files are not
supported; CP/M file sizes round up to 128 bytes; long names are shortened
for CP/M. Format a directory disk only with its own system.

## Quick Disk

The Quick Disk takes an `.MZQ` image or a **directory of `.mzf` files**.
Mount an `.MZQ` now with the explorer (select it: `CR` boots it, `F3` →
`Q` mounts it), or keep an image or directory in the drive with
**[Setup → Drives](settings.md#drives) → Quick Disk** (at once; save on the
Exit page to keep it).

- With a directory, its `.mzf` files are the disk's content, in the order
  of the directory; booting from the Quick Disk loads the first one. Saving from the
  MZ-800 creates a real `.mzf` file (named after the program; saving the same
  name again overwrites it). Formatting deletes all `.mzf` files in the
  directory.
- An `.MZQ` image is written in place.
- `write_protected` makes either kind read-only; an `.MZQ` file with the
  read-only attribute is protected too.

Booting from the Quick Disk (`Q` in the menu) needs the 9Z-504M ROM; other
ROMs have no Quick Disk driver.

## SRAM boot card

The MZ-800 can boot from a battery-backed SRAM card. MZPico emulates one —
that is how the boot menu appears a moment after power-on or reset. At the
monitor prompt, the `EB` command starts it too.

Its image is `@menu` (the boot menu). It can be any `.MZF` program instead,
which the machine then boots directly — but the menu, explorer and Setup
start from `@menu`, so keep it unless you really want something else.
Setup does not let you remove or switch off this device.

**[Setup → Devices](settings.md#the-sram-cards-own-rows)** → SRAM card
has its other options:

- **Boots at start** (`allow_boot`). Off, the card does not answer the
  ROM's SRAM card probe any more. The ROM asks before every use — at
  power-on, at reset and for the monitor's `EB` and `ES` commands — so
  nothing starts the menu then, and Setup cannot be reached to undo it:
  remove `allow_boot=false` from `mzpico.ini` on a PC. Setup → Devices
  therefore refuses to switch it off while the image is `@menu` or
  `@explorer`; All settings does not. (A program that
  reads the card's ports without asking still gets the data.)
- **Copy into RAM** (`in_ram`) and **Read only** (`read_only`). Normally the
  menu is served straight from the firmware and cannot be written. With a
  copy in RAM (12 KB for `@menu`, 22 KB for `@explorer`) and Read only
  "no", the MZ-800 can write the card like a real SRAM card: the monitor's
  `ES` copies a program from tape to it, and that program boots at the next
  reset. The
  room is the image's length. The menu returns when the card itself
  restarts (power-on). `read_only` counts only together with `in_ram`; an
  image file (`image=sd:/program.mzf`) is always read only and never
  copied.
- `size` is not used while the card has an image — the card is as long as
  the image.

## PicoRD RAM disk

MZPico's own RAM disk. It works on **every board**, and the bundled BASIC
(`@basic`, with Quick Disk and PicoRD support) has a driver for it, so it is
ready to use from BASIC. The PicoRD build of Prince of Persia uses it.

Set it up in **[Setup → RAM disks](settings.md#ram-disks)**: size, where
the content is kept, write protect — the page also says whether the choice
fits the card's memory. It applies after **Exit → Save and restart**.

- By default it is kept in the file `flash:/pico_rd.img` (**Storage: a
  file**): it keeps its content when switched off and costs almost no RAM.
- **Storage: RAM** (an empty `image`): it lives in the Pico's RAM and is
  empty after power-up.
- **Storage: image+RAM** (`mode` = `cow`) gives a large, fast disk from an
  image in the internal flash — see [COW RAM disk](ramdisk-cow.md).

Programmers: its port interface is described in
[design/picord-ports.md](design/picord-ports.md).

## Paged RAM disk

*(Deluxe board)* An MZ-1R18-style RAM disk with 64 KB pages, as MZ-1R18
software expects. Switch it on in **[Setup → RAM disks](settings.md#ram-disks)**
(`CR` on *Paged RAM disk*), then **Exit → Save and restart**.

- Set **Size** to 128K or more (`size` = `131072`) for software that
  switches pages — with one page (the default 64K) every page select lands
  on page 0. The page says whether the size fits in RAM; in a file or as
  image+RAM it costs little RAM.
- **Storage**: RAM (lost at power-off), or a file (`image`).
- **Storage: image+RAM** (`mode` = `cow`) gives a large, fast disk from a flash image — see
  [COW RAM disk](ramdisk-cow.md). The MZ-1R18 build of Prince of Persia
  runs this way (its PicoRD build uses the PicoRD disk, on any board).
- The card has one COW disk: if both `ramdisk` and `pico_rd` use
  `mode=cow`, the first section in the file gets it.
- On the Frugal board use the PicoRD disk instead.

## Sound

*(Deluxe board)* Both MZ-800 sound sources play in stereo through the card's
sound output:

- **`psg`** — the SN76489 sound chip: three tone channels and noise, each
  with its own place in the stereo picture.
- **`ctc`** — the beeper: monitor beeps, BASIC `MUSIC`, MZ-700 melodies and
  the 1-bit music of many games (including ZX Spectrum ports) — whether a
  program uses the MZ-800 ports (`0xd0`–`0xd7`) or the MZ-700 memory
  addresses (`0xE004`–`0xE008`).

Set the volume and the stereo position by ear in
**[Setup → Sound](settings.md#sound)**: the sliders apply at once;
[save](settings.md#saving) to keep them.

The beep right at power-on plays before the card's sound has started; you
hear it only from the machine's own speaker.

## See also

- [Setup](settings.md) — changing all of this on the MZ-800
- [Common setups](recipes.md) — ready-made configurations
- [Configuration](configuration.md) — every key of every section
