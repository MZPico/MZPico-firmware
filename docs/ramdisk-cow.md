# COW RAM disk: large, fast RAM disks from flash

Some programs — the RAM-disk version of Prince of Persia, for example — read
their data from a RAM disk constantly and need it to be both **large**
(512 KB or more) and **fast**. The Pico does not have that much RAM, and an
ordinary file-backed disk is too slow. The `cow` mode solves this:

- the disk's content is an **image file in the card's internal flash**,
  read directly at full speed;
- every part the MZ-800 *changes* is kept in a small RAM pool
  ("copy-on-write", hence COW);
- with **learn** (on by default) the card writes changes back into the image
  when the pool fills up, so the image gradually becomes what the program
  needs and later starts run without waiting.

Either RAM disk can use it: `pico_rd` (every board) or `ramdisk` (Deluxe).
Use the one your program's build expects: the PicoRD build of Prince of
Persia needs `pico_rd`, its MZ-1R18 build needs `ramdisk` (Deluxe only).

## Set up a COW RAM disk

1. If the program comes with a RAM-disk image, copy it onto the card's
   internal flash over USB (the `MZ800PICO` drive, MZ-800 off) — for example
   `POP800RD.IMG`. Without one, skip this: the card creates a blank image.
2. On the MZ-800, open **[Settings → RAM disks](settings.md#ram-disks)**
   and, under the MZPico RAM disk (or the paged RAM disk on a Deluxe
   board):
   - **Storage** → `image+RAM (cow)` (`mode=cow`);
   - **Image** → pick `POP800RD.IMG` on `flash:/` (it must be on `flash:/`);
     the size becomes the image's. Without a prepared image keep the image
     the page filled in and set **Size**, for example 512K;
   - check that **Fits?** says yes: the pool (72 KB by default) and the
     disk's tables must fit in RAM, a new image on `flash:/`.
3. **Config → Restart the card.**

The pool size and learning are under **Advanced...** on that page.

Or in `mzpico.ini`:

```ini
[pico_rd]
image=flash:/POP800RD.IMG
mode=cow
size=512K
```

## What to expect

- **The first start of a program is slower**: the image does not know its
  data yet, so the card writes it as the program fills the disk (short
  pauses, a few seconds in all for Prince of Persia's boot). From the next
  start on the program runs from the learned image without pauses.
- **The disk behaves like real RAM**: its changes survive MZ-800 resets and
  are gone at power-off — except what learn has written into the image.
- **The image file changes** while learning. To keep a prepared image
  exactly as copied, set `learn` to `false`. Then, when the pool is full,
  further changes are lost: raise `cow_pool` (in KB, default 72).
- A new version of the program simply learns again by itself.
- Changing the image file over USB takes effect at the next power-up; do it
  with the MZ-800 off.
- The card has **one** COW disk: if both `pico_rd` and `ramdisk` use
  `mode=cow`, only the first section in the file gets it.
- The internal flash of a 2 MB Pico holds about 1.1 MB: room for a 1 MB
  image.

## Settings

| Setting | Default | Meaning |
|---------|---------|---------|
| `cow_pool` | `72` | RAM pool in KB for changed blocks (1–255) |
| `learn` | `auto` = on | `false`: never write to the image; `frozen`: stop learning, keep what was learned. (With `auto`, an image file longer than `size` is left untouched.) |
| `learn_converge` | `2` | Starts without new write-backs until the image counts as learned |
| `learn_freeze_after` | `0` | Stop learning after N starts that still write back (`0` = never) |
| `learn_batch`, `learn_reserve`, `learn_cap`, `learn_sync`, `learn_sync_ms` | | Fine tuning — see the technical details |

On a Pico W, the REST API shows the disk's state and can clear, freeze or
re-learn it (see [WiFi and cloud](cloud.md#rest-api)).

## See also

- [Devices](devices.md#picord-ram-disk) — the RAM disks
- [Technical details of COW and learn](design/ramdisk-cow-learn.md) — how it
  works inside, all counters, the Prince of Persia measurements
