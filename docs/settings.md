# Settings

Settings is the card's setup program on the MZ-800 itself. Press **`S`** in
the [boot menu](boot-menu.md).

![Settings: the Card page](../resources/screenshots/settings-card.png)

## What you can do here

| I want to… | Go to |
|------------|-------|
| Connect to WiFi | [WiFi](#wifi) → `CR` |
| Set the volume or stereo position | [Sound](#sound) |
| Set the date and time or the time zone | [Clock](#clock) |
| Put a disk image into a drive, change a device's port, switch a device on or off | [Options](#options) |
| Back up the configuration, go back to the backup or to the defaults | [Config](#config) |
| Make a change take effect | [Config](#config) → *Restart the card* |
| See the firmware version, free space, the SD card | [Card](#card) |

## The screen

The page list is on the left, the selected page on the right, its keys in
the footer. The pages, in this order, appear when the board has what they
need:

| Page | Shown on |
|------|----------|
| [Card](#card) | every board |
| [WiFi](#wifi) | Pico W boards |
| [Sound](#sound) | Deluxe boards |
| [Clock](#clock) | every board |
| [Config](#config) | every board |
| [Options](#options) | every board |

| Key | Action |
|-----|--------|
| Cursor Up / Down | Pick a page |
| `CR` | Enter the page: the cursor moves into it (on the WiFi page: change the network; on the Card page `CR` does nothing, `R` refreshes) |
| inside a page | Up / Down pick a row, `CR` edits or runs it, `ESC` back to the page list |
| `ESC` (in the page list) | Back to the boot menu |

Text is typed as in the [explorer](explorer.md#text-entry): lowercase
letters, `SHIFT` for uppercase. Questions that change files ask `Y`/`N`
first.

Most changes are written into the `mzpico.ini` the card booted from at once
and take effect after **Config → Restart the card**. WiFi, Sound and the
time zone apply immediately.

## Card

What the card is and what it holds:

- firmware version, board (Frugal / Deluxe, Pico W), flash size and CPU
  clock, the Pico's unique ID, uptime and free RAM;
- which `mzpico.ini` is in use;
- `flash:/` and `sd:/` size and free space;
- the SD card's identity from its CID register: maker, product name, type
  (SD / SDHC/XC), revision, serial number and manufacturing date. (Cheap
  cards often carry a famous maker's ID.)

`R` refreshes the page. The first look at a large SD card can take a few
seconds (its free space is counted once).

## WiFi

*(Pico W)* The configured network, the connection state, the card's IP
address and the REST API port.

`CR` changes the network:

1. The card scans (a spinner in the top right corner; `ESC` stops waiting).
2. Up to 16 networks are listed, strongest first: name (`*` marks the
   current one), signal bars, and `open` for networks without a password.
   **Other network…** types the name of a hidden network.
3. For a secured network, type its password.
4. The card leaves its network and joins the new one at once — no restart —
   and saves `wifi_ssid` / `wifi_password` into `[cloud]` of the
   `mzpico.ini` it booted from. The page waits up to about a minute for the
   outcome: the IP address, `Failed` (wrong password or name), or
   `Still connecting`. If the network was joined but the file could not be
   written, the page adds "Not saved to mzpico.ini" (the card then forgets
   the network at its next restart).

![Settings: the WiFi page](../resources/screenshots/settings-wifi.png)

![Settings: picking a WiFi network](../resources/screenshots/settings-wifi-scan.png)

## Sound

*(Deluxe)* Volume and stereo position of the two sound sources, as sliders:

- **PSG** (`[psg]`): Volume, and the pan of Tone 1, Tone 2, Tone 3 and Noise;
- **Beeper** (`[ctc]`): volume and pan.

Only sound devices that are configured and switched on are listed; with
none, the page says "No sound device in the ini" (add `psg` or `ctc` on the
Options page). A volume
slider fills up to its knob; a pan slider runs from L to R with a mark in
the centre.

| Key | Action |
|-----|--------|
| Up / Down | Pick a slider |
| Left / Right | Move it by 5 (with `SHIFT` by 1); holding the key repeats |
| `T` | Play a short test sound on that channel (the beeper rows: the monitor beep) |
| `ESC` | Back to the page list |

Every change is heard at once ("Changes are heard at once" at the top of the
page); the footer reads `Lt/Rt move SHIFT fine T test ESC`. The value is
saved into `mzpico.ini` when you leave the slider.

![Settings: the Sound sliders](../resources/screenshots/settings-sound.png)

## Clock

The card's **date and time**. Files saved from the MZ-800 get them, and
programs that read the Unicard clock get the real time. Summer time switches
by itself, following the time zone.

- On a **Pico W** the clock sets itself from the internet (NTP) as soon as
  WiFi connects, and again every few hours.
- Without WiFi, set the date and time here.
- The card has no battery for its clock: the time is **lost when the card
  restarts** — power-off, *Restart the card*, or a full restart with RESET
  twice. A single MZ-800 RESET keeps it. On a Pico W, NTP sets it again
  once WiFi is connected.

The page shows the date, the time, the time zone and where the time came
from (NTP and how many minutes ago, set by hand, or not set), and on a Pico W
the NTP server. `CR` enters the page; pick an action and press `CR`:

| Action | What it does |
|--------|--------------|
| Set the date and time | Type `YYYY-MM-DD HH:MM`; a date that does not exist (such as 30 February) is refused |
| Time zone | Pick one of 11 zones (Central Europe, UK/Ireland, Western and Eastern Europe, Moscow, US Eastern/Central/Mountain/Pacific, Japan, UTC) or **Other** to type a POSIX TZ string. Applies at once; if you set the clock by hand, you are asked "Keep the time it showed? Y/N". Default: Central Europe |
| NTP server | *(Pico W)* Type a server; empty = the default `pool.ntp.org`, `off` = no network time. Applies after *Restart the card* |

If the time zone in the configuration cannot be understood, the card uses
Central Europe and the page says "Zone not understood: CET".

The settings are stored in `[clock]`, see [Configuration](configuration.md#clock).

![Settings: the Clock page](../resources/screenshots/settings-clock.png)

## Config

Which configuration file is used, and what to do with it:

- **In use**: `sd:/mzpico.ini`, `flash:/mzpico.ini`, or none (defaults).
- Which `mzpico.ini` and `mzpico.bak` files exist on `sd:/` and `flash:/`.
  At start the card reads `sd:/` first.

Actions (only the ones possible right now are listed; each asks `Y`/`N`):

| Action | What it does |
|--------|--------------|
| Copy it to sd:/ (or flash:/) | Copies the file in use to the other volume; a file already there is kept as `mzpico.bak` |
| Restore the backup | Swaps `mzpico.ini` and `mzpico.bak` in the volume in use — doing it again undoes it |
| Default settings | Writes the built-in default configuration; the current file is kept as `mzpico.bak` |
| Restart the card | Saves everything, restarts the card so it reads `mzpico.ini` again, and returns to the boot menu after a few seconds — no power cycle |

If the screen freezes after *Restart the card*, press RESET: the card is up
by then.

![Settings: the Config page](../resources/screenshots/settings-config.png)

## Options

Every `mzpico.ini` setting, edited on the MZ-800.

1. `CR` lists the sections of the ini, marked "(switched off)",
   "(unknown type)" or "(other board)" where that applies, followed by
   **Add a section…**.

   ![Settings: the Options section list](../resources/screenshots/settings-options-sections.png)

2. `CR` opens a section: the keys its device knows, each with its value or
   (dimmed) its default; below the list the full value and a one-line
   description of the selected key. Keys the card does not know follow as
   plain text, then **Add a key…**.
3. `CR` edits the selected key:

| Key type | Editing |
|----------|---------|
| on/off | `CR` toggles it |
| choice | `CR` steps to the next value; `auto` removes the key (the default applies) |
| number, port | typed and range-checked (`0x` for hex, e.g. `0xE9`) |
| text | typed |
| path (a disk image, a program) | picked in the [file picker](#the-file-picker) |

| Key | In the section list | In a section |
|-----|---------------------|--------------|
| `CR` | Open the section | Edit the key |
| `DEL` | Remove the section (after `Y`) | Reset the key to its default (removes it) |
| `ESC` | Back | Back to the section list |

- **Add a section…** offers the device types this board supports, plus
  `cloud` (Pico W), `clock` and `menu`; a second
  device of a type gets a numbered name (`fdc2`) and asks for its own
  `base_port`.
- `[pico_mgr]` and `[sramdisk]` are needed for the menu: they cannot be
  removed or switched off here.
- Values that are too long for the editor are shown but not editable
  ("Too long: edit it on a PC").

The key list with types, ranges and defaults comes from the firmware, so it
always matches the firmware version — see [Configuration](configuration.md).

![Settings: editing a section on the Options page](../resources/screenshots/settings-options-keys.png)

### The file picker

`CR` on a path key (`image_disk1`, `image`...) opens a small browser of
`sd:/` and `flash:/` instead of a text field. It starts in the folder of the
current value with the cursor on it; a key without a value starts where you
picked last. Only what the key can use is listed: DSK images for a floppy
drive, MZQ for the Quick Disk, MZF programs (and `@menu`, `@explorer`) for
the SRAM card, any file for a RAM disk image. Folders are always listed, in
cyan, with a `/`; the first line says what can be picked, the second where
you are.

| Key | Action |
|-----|--------|
| Up / Down | Move; past the end of the list the next 14 entries are loaded |
| Left / Right | 14 entries back / forward (`<` `>` in the top line: there is more) |
| `CR` | Open the folder (`../` = one up; above a volume's root: the list of volumes) or take the file |
| `F1` | Take the **folder** under the cursor (floppy drives and the Quick Disk accept a directory) |
| `F2` | Type the path, starting in the current folder: for a file that does not exist yet (a floppy image to be created and formatted) |
| `DEL` | None: the key is removed |
| a letter or digit | Jump to the first name that begins with it |
| `ESC` | Cancel |

Folders and files are sorted by name, folders first. A name longer than its
row is shown whole under the list. A value holds 63 characters: entries
whose path would be longer cannot be used and are not listed ("2 not shown:
path too long").

## See also

- [Devices](devices.md) · [Common setups](recipes.md) · [Configuration](configuration.md) (the file behind it)
