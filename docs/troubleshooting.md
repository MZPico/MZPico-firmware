# Troubleshooting

## The boot menu does not appear

- **Press RESET twice within a few seconds.** This restarts the card
  completely. If the menu still does not come, press RESET once more: after a
  full restart the card can be a moment later than the MZ-800 looking for it.
  (How RESET behaves: [Getting started](getting-started.md#resetting-the-mz-800).)
- **Was the card connected to USB?** A card that started while powered from
  USB, before the MZ-800 was on, stays in USB mode. Unplug USB, switch the
  MZ-800 off and on.
- **Did a firmware update from the SD card not finish?** (Power off while it
  was writing.) The card then has no firmware and waits as the `RPI-RP2`
  drive on a PC: copy the `.uf2` onto it
  ([Updating the firmware](settings.md#updating-the-firmware)).
- **A recent configuration change?** A mistake in `mzpico.ini` (a malformed
  line, a wrong port list) stops the card at boot, and it looks dead. Put the
  card on USB (MZ-800 off) or take out the SD card, and fix or remove
  `mzpico.ini` on a PC — without one on the SD card, the one on the internal
  flash is used. `mzpico.bak` next to it holds the settings from before the
  last save in Setup: rename it to `mzpico.ini`. After an edit on a PC, **Setup → Config →
  Check for problems** finds such mistakes before the card restarts — as long
  as the card still runs with the old configuration.
- **No `mzpico.ini` at all?** Without one on the SD card *and* on the
  internal flash, the card stops at boot. A blank flash is formatted (with
  a default file) the first time the card is used over USB, but flash that
  already holds something — a Pico used for another project — is never
  formatted by itself. Flash the formatter (`mzpico_format_2m_<version>.uf2`
  or `_16m_`) and then the firmware again, or put a `mzpico.ini` on the SD
  card.
- **A device the menu needs did not fit in RAM?** If the configuration asks
  for more RAM than the board has (large RAM-backed disks), the device that
  fails to get it may be one the menu depends on, and the menu looks dead.
  Use file-backed images or smaller sizes (see
  [Configuration → RAM budget](configuration.md#ram-budget)).
- **`[pico_mgr]` or `[sramdisk]` removed or switched off?** The menu needs
  both. Setup refuses this, but an edited file may not — add them back:

  ```ini
  [sramdisk]

  [pico_mgr]
  ```

## A device is missing

A device that is configured but does not show up (for example, a drive the
explorer does not list) was **skipped at boot**. Open **Setup → Devices → All settings**:
the section list shows why for most cases.

- it needs a board you do not have (`ramdisk`, `psg`, `ctc` are Deluxe only;
  marked "(other board)");
- it is switched off (marked "(switched off)"): open the section, set
  `enabled` to on, then **Exit → Save and restart**;
- **it did not fit in RAM.** RAM-backed RAM disks and large pools take the
  most. Use file-backed images or smaller sizes — see
  [Configuration → RAM budget](configuration.md#ram-budget). The Pico W and
  16 MB builds have less RAM to spare.
- two devices are set to the same ports: they conflict and do not work —
  give each its own `base_port` (Setup → Devices → All settings → the section →
  `base_port`).

## The flash shows "no medium" after an update

Since v0.6.0 the internal flash volume on 2 MB Picos is larger (1152 KB).
A 2 MB card coming from an older release shows "no medium" over USB until it
is formatted once with `mzpico_format_2m_<version>.uf2`, which **erases** the
flash volume — copy its files off over USB **before** updating. Until then the
MZ-800 boots only if there is a `mzpico.ini` on the SD card. 16 MB cards are
not affected.

A damaged flash volume is never reformatted by itself — it also shows as
"no medium"; format it with the formatter UF2.

On 16 MB boards, a flash volume created before v0.3.0 works but lacks the
protection against power loss during writes; copy the files off and reformat
to upgrade it.

## My settings are gone after RESET

Setup keeps changes in memory until you save them; RESET and power-off
drop them. Leave Setup with **Exit → Save and exit**. A `*` in the title and
before a page's name means that something is not saved yet
([Saving](settings.md#saving)).

## "flash:/ is full" when settings are saved

Saving writes a second copy of `mzpico.ini` before the old one goes, so a few
KB must be free on the volume it is on. Setup → Card shows the free space.
Delete or move something: RAM disk images (`pico_rd.img`, `ramdisk.img`) are
usually the largest files on `flash:/`. The settings you had are not damaged,
and the unsaved ones stay in memory as long as you do not leave Setup.
Firmware up to v0.7.0 says "Disk error" instead.
The backup `mzpico.bak` needs no room while saving (the old file only changes
its name); an older `mzpico.bak` is given up first if that makes the save fit.
You can also keep the settings on the other volume: Setup → Config →
**Settings stored on**.

## "sd:/ ini could not be moved"

You moved the settings from `sd:/` to `flash:/`. They are written on
`flash:/`, but `sd:/mzpico.ini` could not be renamed to `mzpico.bak`, and as
long as it is there the card reads it first. Usually the SD card is
write-protected: unlock it and save again.

## Only `mzpico.bak` is left

A save was cut off while it renamed the files: the power went off, or the
card (a worn or loose SD card) refused both the last step and the way back. If
Setup is still open, save again. Otherwise rename `mzpico.bak` to
`mzpico.ini` on a PC: it is complete and holds the settings from before that
save. A `mzpico.ini.tmp` next to it has the new ones, but it may be
incomplete: use it only if you have looked through it and nothing is missing
at its end. The card does not read `mzpico.bak` by itself: with nothing else it stops
at the start, with a `mzpico.ini` on the other volume it uses that one.
(After the explorer's "add to boot menu" the complete file is called
`mzpico.ini.old`.)

## Restarting the card from Setup freezes the screen

Press RESET once: the card has restarted by then and the menu appears.

## WiFi does not connect

- Check the network name and password on **Setup → WiFi**; `Failed`
  means a wrong password or a network out of reach.
- Only 2.4 GHz networks work (the Pico W has no 5 GHz radio). WPA3-only
  networks are not supported.
- A network whose name contains unusual control characters is not listed:
  choose **Other network…** and type it.
- **"Stored password unreadable"** on the WiFi page (State: password
  needed): the saved password was scrambled by another MZPico — the SD card
  was moved from another card, or the `mzpico.ini` was copied from one. Each
  card can only read what it wrote itself. Press `CR`, pick the network and
  enter the password again, then save (**Exit → Save and exit**). (The same message appears if the
  `wifi_password_enc` line was damaged by hand-editing.)
- **After a downgrade** to firmware v0.7.0 or older the card no longer
  connects: those versions do not know `wifi_password_enc`. Enter the
  password again on its Settings → WiFi page (or put `wifi_password=` into the ini).
- Hand-edited ini: a non-empty `wifi_password=` line always wins over
  `wifi_password_enc=`. To switch to an open network delete both lines.

## The time is wrong

- The time is lost whenever the card restarts (power-off, *Restart the
  card*, RESET twice): it has no battery for its clock. On a Pico W it comes
  back by itself once WiFi connects; without WiFi set it again in
  Setup → Clock.
- An hour or more off: pick your time zone in Setup → Clock. If the page
  says "Zone not understood", the zone text is wrong and Central Europe is
  used — pick a zone from the list. Save it with **Exit → Save and exit**.

## Writing to the internal flash is slow

Every save on `flash:/` updates the flash filesystem's map, which takes tens
of milliseconds. Bulk writes — formatting a floppy image, copying many files
under CP/M — are several times slower than on the SD card. Keep working disks
on `sd:/`.

## Known limitations

- Only extended DSK floppy images are supported, not the standard DSK
  variant. Copy-protected disks that rely on low-level tricks do not work.
- Quick Disk boot needs the 9Z-504M ROM (JSS and Willy's ROMs have no Quick
  Disk driver).
- Folders mounted as floppies cannot be booted; BASIC BRD random-access files
  are not supported on them; only 720 KB LEC CP/M disks.
- Sound needs the Deluxe board. The power-on beep is heard only from the
  machine's own speaker.
- Software written for MZPico's protocol before v0.4.0 (port 0x40) no longer
  works.
- A real Unicard and MZPico cannot share one machine.
- The card's clock is not battery-backed.

## See also

- [Getting started](getting-started.md) · [Configuration](configuration.md) · [Setup](settings.md)
