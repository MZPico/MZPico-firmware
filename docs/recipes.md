# Common setups

Ready-made setups for typical uses. Each one is done in Setup on the
MZ-800 (`S` in the boot menu); the matching `mzpico.ini` lines are shown for
reference.

## A game collection on the SD card

**Goal:** many programs and disk images, started from the explorer or with
one key from the boot menu.

1. Copy the files onto the SD card, sorted into folders you like
   (`sd:/games`, `sd:/demos`, …). `.MZF` programs, `.DSK` floppy images and
   `.MZQ` Quick Disk images all start with `CR` in the explorer.
2. For your favourites: in the explorer select the file and press
   `SHIFT`+`F5`, press a key (say `P`) and type a name. The boot menu now has
   `P` for it.

No configuration is needed for this. The menu entries end up in `[menu]`:

```ini
[menu]
key_b=Basic|@basic
key_e=Explorer|@explorer
key_p=Prince of Persia|sd:/games/pop.dsk
```

## CP/M with a data disk that is a PC folder

**Goal:** boot CP/M from a disk image, and exchange files with the PC through
a folder on the SD card.

1. Copy the CP/M boot disk (an extended `.DSK`) onto the SD card, and create
   a folder for your files, for example `sd:/cpm_files`.
2. **Setup → Devices → All settings → fdc**: set `image_disk1` to `sd:/cpm_boot.dsk`,
   `image_disk2` to `sd:/cpm_files` and `fs_disk2` to `cpm`.
3. **Exit → Save and restart**, then `F` in the boot menu boots CP/M.
   Drive B shows the folder's files; what you save there appears in the
   folder on the PC.

```ini
[fdc]
image_disk1=sd:/cpm_boot.dsk
image_disk2=sd:/cpm_files
fs_disk2=cpm
```

The same works for Disk BASIC: a folder with `fs_disk2` set to `basic`
shows its `.mzf` files as a BASIC disk. Only LEC CP/M 2.2 with 720 KB disks
is supported for folders.

## A Quick Disk you can save to

**Goal:** a Quick Disk whose saved programs land as `.mzf` files on the SD
card.

1. Create a folder, for example `sd:/qd`, and copy `.mzf` files into it.
2. **Setup → Devices → All settings → qd**: set `image` to `sd:/qd`.
3. **Exit → Save and restart.**

```ini
[qd]
image=sd:/qd
```

## A large RAM disk (Prince of Persia and similar)

**Goal:** a 512 KB RAM disk that is fast enough for programs that stream
from it.

This is for the **PicoRD build** of Prince of Persia (any board). Its
MZ-1R18 build needs the paged `ramdisk` instead — Deluxe only, same settings
in a `ramdisk` section.

1. Copy the program's RAM-disk image onto the internal flash over USB (or
   let the card create one).
2. **Setup → RAM disks**, under *MZPico RAM disk*: `CR` on **Storage**
   until it says `image+RAM (cow)`; `CR` on **Image** and pick
   `POP800RD.IMG` on `flash:/` — the size follows the image (512K). Without
   a prepared image, leave the image as it is and step **Size** to 512K.
   **Fits?** should say yes.
3. **Exit → Save and restart.** The first start is slower while the card
   learns the image; later starts are quick.

```ini
[pico_rd]
image=flash:/POP800RD.IMG
mode=cow
size=512K
```

More in [COW RAM disk](ramdisk-cow.md).

## Sound levels *(Deluxe)*

**Setup → Sound**: move the sliders with Left/Right, `T` plays a test
sound. Changes are heard at once; **Exit → Save and
exit** keeps them.

## WiFi and the clock *(Pico W)*

**Setup → WiFi → `CR`**, pick the network, type the password. The card
then sets its clock from the internet; pick your time zone in **Setup →
Clock** if you are not in Central Europe. **Exit → Save and exit** makes
the card remember both.

## The smallest working configuration

The card needs only two sections to start the menu (the boot card and the
management device); everything else is optional:

```ini
[menu]
key_e=Explorer|@explorer

[sramdisk]

[pico_mgr]
```

## See also

- [Setup](settings.md) · [Devices](devices.md) · [Configuration](configuration.md)
