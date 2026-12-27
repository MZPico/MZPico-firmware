# File explorer

The explorer browses the card's storage — `sd:/`, `flash:/` and, on a Pico W,
`cloud:/` — and launches programs and disk images. Start it from the
[boot menu](boot-menu.md) (`E` in the default configuration).

The explorer does something with a file now; [Setup](settings.md) decides how
the card is from now on.

![The MZPico file explorer](../resources/screenshots/explorer.png)

## Moving around

| Key | Action |
|-----|--------|
| Cursor Up / Down | Previous / next entry |
| Cursor Left / Right | 20 entries back / forward |
| `A`–`Z`, `0`–`9` | Jump to the first name starting with what you typed (case-insensitive); any cursor key starts a new search |
| `CR` | Open a directory (`..` goes up), or launch the selected file |
| `F2` | Next storage device (`sd`, `flash`, `cloud`) |
| `F5` | Back to the boot menu |

The explorer shows directories and launchable files (`.MZF`, `.M12`,
`.DSK`, `.MZQ`); `SHIFT`+`F4` toggles all files. A directory lists at most
600 entries. The explorer remembers where you were (and your recent
launches) in `mzpico.sav` on the card.

The icon in the top right corner shows the WiFi state on a Pico W: blinking
while connecting, steady when connected. When WiFi connects while the
explorer is open and you have not typed anything yet, the view jumps to
`cloud:/`.

## Launching

| File | What happens |
|------|--------------|
| `.MZF`, `.M12` | Loaded and started |
| `.DSK` | Mounted into floppy drive 1 and booted through the ROM |
| `.MZQ` | Mounted into the Quick Disk and booted through the ROM |

Programs from `cloud:/` are downloaded into the card's RAM first; files up
to about 49 KB load, the `F1` panel shows the current limit (`Cloud max`).

## Function keys

The footer shows the keys — `Inf Dev Mnt Rec Quit`; holding `SHIFT` switches
it to `Del Ren Mkd All Menu`.

| Key | Footer | Action | `SHIFT` + key | Footer | Action |
|-----|--------|--------|---------------|--------|--------|
| `F1` | Inf | File information | `SHIFT`+`F1` | Del | Delete the selected file or (empty) directory, after `Y` |
| `F2` | Dev | Next device | `SHIFT`+`F2` | Ren | Rename |
| `F3` | Mnt | Mount manager | `SHIFT`+`F3` | Mkd | New directory |
| `F4` | Rec | Recent launches | `SHIFT`+`F4` | All | Show all files / only launchable ones |
| `F5` | Quit | Back to the menu | `SHIFT`+`F5` | Menu | Add the selected file to the boot menu |

### F1 — file information

Name, type and size; for an MZF its Sharp name, attribute, load and execute
addresses; for a DSK its tracks, sides and creator. On a Pico W also
`Cloud max`, the largest cloud program that fits right now. (The firmware
version is on Setup's Card page, the IP address on its WiFi page.) On a `cloud:/` file, `S`
saves it onto the card, into the root of `sd:/` (or of `flash:/` without an
SD card).

![The F1 file information panel](../resources/screenshots/explorer-info.png)

### F3 — mount manager

Shows what is in floppy drives 1–4 and in the Quick Disk. With a `.DSK`, a
`.MZQ` or a directory selected:

- `1`–`4` mount it into that floppy drive (a directory is served as a
  Disk BASIC or CP/M disk, see [Devices](devices.md#use-a-directory-as-a-floppy));
- `Q` mounts an `.MZQ` into the Quick Disk;
- `B` boots it (DSK / MZQ).

Mounts made here last until the next MZ-800 reset ("Mounted here: until
RESET"); then the drives return to what `mzpico.ini` configures. (Only if you
saved settings [loaded as a whole](settings.md#config) and did not restart the
card yet, they return to what they had before.) To keep a disk in a drive,
choose it in [Setup → Drives](settings.md#drives) and save.

![The F3 mount manager](../resources/screenshots/explorer-mounts.png)

### F4 — recent launches

The last eight programs or images started from the explorer; `1`–`8`
starts one again.

![The F4 recent launches](../resources/screenshots/explorer-recent.png)

### Add to the boot menu

`SHIFT`+`F5` on an `.MZF`, `.M12`, `.DSK` or `.MZQ` on `sd:/` or `flash:/`
asks for a key (`A`–`Z`, `0`–`9`; not the built-in `F`, `Q`, `C`, `M`, `S`) and a description,
then writes `key_<x>=<description>|<path>` into `[menu]` of the
`mzpico.ini` the card booted from. The path may be at most 40 characters.
The menu shows the entry at its next start, and the explorer says where it is
edited: "Added as K. Edit it in Setup". To change or remove entries:
[Setup → Menu](settings.md#menu).

## Text entry

Names (rename, new directory, menu description) are typed with the MZ-800
keyboard: letters are lowercase, `SHIFT` gives uppercase; `DEL` deletes
left of the cursor, `INST` inserts a space, cursor Left/Right move, `HOME`
jumps to the start, `CLR` clears; `CR` accepts, `ESC` cancels. (`ESC` in
these docs is the MZ-800's **BREAK** key.)

## See also

- [Setup](settings.md) · [Devices](devices.md) · [Common setups](recipes.md)
