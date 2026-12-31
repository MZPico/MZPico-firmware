# Setup

Setup is the program on the MZ-800 itself that changes how the card works
(called "Settings" up to v0.7.0). Press **`S`** in the
[boot menu](boot-menu.md).

![Setup: the Card page](../resources/screenshots/settings-card.png)

## What you can do here

| I want to… | Go to |
|------------|-------|
| Connect to WiFi | [WiFi](#wifi) → `CR` |
| Set the volume or stereo position | [Sound](#sound) |
| Put a disk image or a folder into a floppy drive or the Quick Disk, write-protect it | [Drives](#drives) |
| Set up a RAM disk: size, kept in RAM or in a file, a large game disk | [RAM disks](#ram-disks) |
| Set the date and time or the time zone | [Clock](#clock) |
| Add, change or remove boot menu entries; choose what starts at power-on | [Menu](#menu) |
| Switch a device on or off, move it to other I/O ports | [Devices](#devices) |
| Change any other setting | [Devices](#devices) → [All settings](#all-settings) |
| Back up the configuration, go back to the backup or to the defaults | [Config](#config) |
| Send files from a PC to the card over WiFi | [Receive](#receive) |
| Keep what I changed, or drop it | [Exit](#exit) → *Save*, *Save and exit*, *Discard changes* |
| Make a change take effect | [Exit](#exit) → *Save and restart* |
| See the firmware version, free space, the SD card | [Card](#card) |
| Install another firmware version, from the SD card or (Pico W) over WiFi | [Update](#update) |

## The screen

The page list is on the left, the selected page on the right, its keys in
the footer. The pages, in this order, appear when the board has what they
need:

| Page | Shown on |
|------|----------|
| [Card](#card) | every board |
| [WiFi](#wifi) | Pico W boards |
| [Sound](#sound) | Deluxe boards |
| [Drives](#drives) | every board |
| [RAM disks](#ram-disks) (`RAMdisk`) | every board |
| [Clock](#clock) | every board |
| [Menu](#menu) | every board |
| [Config](#config) | every board |
| [Devices](#devices) | every board |
| [Receive](#receive) | Pico W boards |
| [Update](#update) | every board |
| [Exit](#exit) | every board |

| Key | Action |
|-----|--------|
| Cursor Up / Down | Pick a page |
| `CR` | Enter the page: the cursor moves into it (on the WiFi page: change the network, and `A` opens its advanced settings). The Card page only shows information: there `R` refreshes it |
| inside a page | Up / Down pick a row, `CR` edits or runs it, `ESC` back to the page list |
| `ESC` (in the page list) | To the [Exit](#exit) page: from there Setup is saved and left |

Text is typed as in the [explorer](explorer.md#text-entry): lowercase
letters, `SHIFT` for uppercase. Questions that change files ask `Y`/`N`
first.

## Saving

Setup works like the setup of a PC: what you change is kept in the card's
memory, and `mzpico.ini` is written only when you **save**, on the
[Exit](#exit) page. All pages already show the changed values. **RESET and
switching the machine off drop unsaved changes.**

A **`*`** shows what is not saved yet: one in the title (`MZPico Setup *`),
and one before the name of every page that holds a change:

```
 Card
 WiFi
*Sound
 Drives
 RAMdisk
 Clock
*Menu
 Config
*Devices
 Exit
```

Setting a value back takes its star away. A setting that can be changed on
two pages has its star on the upper one: switching a RAM disk off marks
`RAMdisk`, also when you did it on *Devices*.

Some changes can be heard or used at once, before they are saved. Dropping
the changes, or RESET, takes them back:

| Page | While you change it | Saved | Dropped |
|------|---------------------|-------|---------|
| Sound | heard at once | stays | the levels from before |
| Drives | the disk is in the drive at once | stays | the disks from before are back in the drives. A disk mounted with the explorer's `F3` in a drive you did not touch stays (until RESET, as always) |
| WiFi | the card joins the network at once | stays | back to the network from before; with none, disconnected |
| Clock: time zone | the time is shown in it at once | stays | the zone from before |
| everything else | – | applies after **Restart the card** | nothing happened |
| [Config](#config): loaded settings | nothing yet, whatever they contain | apply after **Restart the card** | nothing happened |

Three things do not wait for a save: the date and time of the clock (they
are not in `mzpico.ini`), the scrambling of a plain WiFi password when
Setup opens, and the explorer's "add to boot menu" (`SHIFT`+`F5`).

If saving fails — `flash:/ is full`, a write-protected card — the page says
"Not saved:" and why. The changes stay in memory, so you can try again, or drop them and
[make room](troubleshooting.md#flash-is-full-when-settings-are-saved) first.

The file from before the save stays as `mzpico.bak`
([previous settings](#config)). It costs no extra room while saving: the new
file is written first, as `mzpico.ini.tmp`, then the names change. Whatever
goes wrong, a complete file is there as `mzpico.ini` or as `mzpico.bak`. In
rare cases only `mzpico.bak` is left: after a power-off in the instant between
the two renames, or when the card refuses the second one and also the way
back. If Setup is still open, save again; otherwise
[rename it](troubleshooting.md#only-mzpicobak-is-left) on a PC.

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
address and the web port.

`CR` changes the network:

1. The card scans (a spinner in the top right corner; `ESC` stops waiting).
2. Up to 16 networks are listed, strongest first: name (`*` marks the
   current one), signal bars, and `open` for networks without a password.
   **Other network…** types the name of a hidden network.
3. For a secured network, type its password.
4. The card leaves its network and joins the new one at once, no restart.
   The page waits up to about a minute for the outcome: the IP address,
   `Failed` (wrong password or name), or `Still connecting`.

The network stays an unsaved change like any other ("Not saved yet: see
Exit"): [save](#saving) it to keep it. Leaving without saving, or RESET,
brings the card back to the network it was on before.

The password is saved scrambled, as `wifi_password_enc` (a plain
`wifi_password` line is removed): see
[the password in mzpico.ini](cloud.md#the-password-in-mzpicoini).

When the page says **State: password needed** and "Stored password
unreadable", the `mzpico.ini` holds a password scrambled by another MZPico
(the SD card or the file came from it). The card did not try to connect;
press `CR`, pick the network and type the password once more.

Opening Setup also tidies an ini edited on a PC: a plain `wifi_password`
line is replaced by the scrambled one (nothing else in the file changes; a
write-protected card simply keeps the plain line).

`A` opens the **advanced** settings: the relay that
[NET games](cloud.md) meet on — **Relay host** (`net_relay`, default
`api.mzpico.com`) and **Relay port** (`net_port`, default 80). `CR` edits a
row, `DEL` puts its default back, `ESC` returns to the WiFi page. They are
stored in `[cloud]` and apply after *Save and restart* on the [Exit](#exit) page.

![Setup: the WiFi page](../resources/screenshots/settings-wifi.png)

![Setup: picking a WiFi network](../resources/screenshots/settings-wifi-scan.png)

## Sound

*(Deluxe)* Volume and stereo position of the two sound sources, as sliders:

- **PSG** (`[psg]`): Volume, and the pan of Tone 1, Tone 2, Tone 3 and Noise;
- **Beeper** (`[ctc]`): volume and pan.

Only sound devices that are configured and switched on are listed; with
none, the page says "No sound device in the ini" (add `psg` or `ctc` with
Devices → [All settings](#all-settings)). A volume
slider fills up to its knob; a pan slider runs from L to R with a mark in
the centre.

| Key | Action |
|-----|--------|
| Up / Down | Pick a slider |
| Left / Right | Move it by 5 (with `SHIFT` by 1); holding the key repeats |
| `T` | Play a short test sound on that channel (the beeper rows: the monitor beep) |
| `ESC` | Back to the page list |

Every change is heard at once ("Changes are heard at once" at the top of the
page); the footer reads `Lt/Rt move SHIFT fine T test ESC`. When you leave
the slider the page says "Changed, not saved yet": see [Saving](#saving).

![Setup: the Sound sliders](../resources/screenshots/settings-sound.png)

## Drives

What is in the floppy drives and in the Quick Disk. Changes here are **made
at once**: the disk is in the drive when the message appears. Once
[saved](#saving) it is also there after a reset of the MZ-800 and after a
restart of the card; unsaved, a reset brings the saved disk back. (The explorer's [`F3`](explorer.md#f3--mount-manager)
mounts a disk only until the next reset.)

![Setup: the Drives page](../resources/screenshots/settings-drives.png)

```
Drive      Disk or folder
Floppy 1   cpm.dsk
Floppy 2   games/       prot
Floppy 3   empty
Floppy 4   empty
Quick Disk demo.mzq
```

One row per drive: the name of the image, a folder with a `/`, `prot` when
it is write-protected, `empty` (yellow). Below the list: the whole path.
`CR` opens the drive:

```
Floppy 2 [fdc]
Disk          games/
Folder format auto: BASIC
Write protect yes
```

| Row | `CR` | `DEL` |
|-----|------|-------|
| **Disk** | The [file picker](#the-file-picker): a `.dsk` image (Quick Disk: `.mzq`) or, with `F1`, a folder | Empties the drive |
| **Folder format** (floppy drives) | How a [folder](devices.md) is shown as a disk: `auto` (BASIC when it holds `.mzf` files, else CP/M; the page shows what was found), `BASIC`, `CP/M`. A folder that is in the drive is mounted again in the new format | Back to `auto` |
| **Write protect** | yes / no, at once | Back to the default (the section's all-drives `write_protected`, else no) |

The message under the list says what happened: `It is in the drive now`,
`The drive is empty now`, `Protected now`…

- **One image or folder, one drive.** Picking what another drive already
  holds (or is configured to hold) is refused: `Already in Floppy 2`. A
  folder in two drives would be changed from two sides.
- **`Set, no RAM to mount it`**: a folder as a disk needs 10–16 KB of the
  card's memory and there was not enough. The setting is changed, the drive is
  empty; pick an image, or free memory (a smaller RAM disk) and restart.
  `Set, but it did not open`: the file is not there or cannot be opened.
- **`Until reset. ini: …`** under the list: the drive holds something else
  than the configuration says — a disk mounted with the explorer's `F3`.
  Picking a disk here and saving makes it permanent.
- **`Not mounted. ini: …`**: the configured disk is not in the drive — it did
  not mount (the file is missing, no memory for a folder) or was taken out
  with the explorer's `F3`. A reset or restart tries it again.
- **`Floppy drives: off`** / **`Quick Disk: off`**: the device is switched
  off or not in `mzpico.ini`. `CR` leads to its switch on the
  [Devices](#devices) page; a device switched on there starts with the next
  restart, and until then its drives say `Not running: after a restart`
  (changes wait for it).
- A second controller (`[fdc2]`) has its drives listed as `fdc2 #1`…

The rows edit `image_disk1`–`4`, `fs_disk1`–`4`, `write_protected1`–`4` of
`[fdc]` and `image`, `write_protected` of `[qd]`
([configuration](configuration.md)).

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
| NTP server | *(Pico W)* Type a server; empty = the default `pool.ntp.org`, `off` = no network time. Applies after *Save and restart* |

If the time zone in the configuration cannot be understood, the card uses
Central Europe and the page says "Zone not understood: CET".

The settings are stored in `[clock]`, see [Configuration](configuration.md#clock).

![Setup: the Clock page](../resources/screenshots/settings-clock.png)

## Menu

Your own entries of the [boot menu](boot-menu.md) — the `[menu]` section of
`mzpico.ini` — and what the card starts at power-on.

![Setup: the Menu page](../resources/screenshots/settings-menu.png)

```
Key and name          Starts
B Basic               @basic
E Explorer         @explorer
1 Flappy          flappy.mzf
2 CP/M 2.2           cpm.dsk
 Add an entry...    4 of 13
At power-on  Boot menu
```

One row per entry, in the order the boot menu shows them (the order of the
file): the key, the name, and the file it starts. Below the list: the whole
path of the selected entry.

| Key | On an entry | On **Add an entry…** | On **At power-on** |
|-----|-------------|----------------------|--------------------|
| `CR` | Open it (below) | Pick what it starts in the [file picker](#the-file-picker) | Pick the program in the file picker |
| `DEL` | Remove it from the menu, after `Y` | – | Back to the boot menu |
| `ESC` | Back to the page list | | |

**Add an entry…** opens the file picker: programs (`.MZF`, `.M12`), disk
images (`.DSK`, `.MZQ`) and, in the list of volumes, the built-in programs
`@basic`, `@explorer`, `@setup` and `@menu`. The entry is created right away,
named after the file, on a free key (the first letter of the name, else the
first free digit), and its page opens so you can change both.

`CR` on an entry opens it. The title shows its place among the entries:

```
Menu entry 1        3rd of 5
Key     1
Name    Flappy
Starts  sd:/games/flappy.mzf
Move up
Move down
```

| Row | `CR` |
|-----|------|
| **Key** | Type the key: one letter or digit. `F`, `Q`, `C`, `M` and `S` belong to the built-in entries and a key used by another entry is refused ("B is taken: Basic"). The entry keeps its place in the menu |
| **Name** | Type the text the menu shows: up to 24 characters, no `\|` |
| **Starts** | Pick another program or disk image |
| **Move up** | The entry goes one place up in the menu: it trades places with the entry above, which the line under the list names ("Goes above: Explorer"). The page answers "Now 2nd of 5" and the cursor stays on the row, so `CR` again moves it further. On the first entry the row is yellow: "It is the first already" |
| **Move down** | The same, one place down |

Moving changes the order of the `key_` lines in `mzpico.ini` and nothing
else: comments and blank lines stay where they are, and a line keeps its own
spelling. Every listed entry takes part, also those the menu cannot use
(see below) — the order is the order of the list. Two cases where a move
changes what the menu shows, and the answer says so instead of the place:
with more than 13 entries, moving across the 13th place ("Now 13th: S is not
shown", "Now 14th: not shown in menu"), and with two entries on one key,
where the upper one is started ("Now 1st: it takes key D", "Now 2nd: its
key is taken"). Moving back undoes it.

Limits, all shown on the page: the menu holds **13** entries of your own
("4 of 13"; with 13 the add row says "The menu is full"), a name is at most
24 characters, and name and path together at most 62 — a file deep in
folders leaves less room for the name.

The boot menu shows the changes as soon as they are [saved](#saving): Exit →
*Save and exit*, and look. No restart is needed.

Entries written by hand that the menu cannot use are shown with the reason
under the list: more than 13 ("Not shown: the menu holds 13", yellow), a
built-in key ("Q is built in: use another"), a key another entry has, no
target, a name of more than 24 characters ("Name over 24: it is cut"), or a
line too long to edit here. An entry `key_s` takes the `S`
key away from Setup ("Takes S: Setup is hidden"): this page never
creates one, so Setup cannot be locked out by accident; give such an
entry another key to get Setup back.

**At power-on** is `[sramdisk] image`: what the ROM boots from the card at
power-on and after RESET.

| Value | Means |
|-------|-------|
| Boot menu | The default (`@menu`; the key is not in the file) |
| File explorer | `@explorer`: straight into the [explorer](explorer.md); `F5` there leads to the menu |
| a program | An `.MZF`/`.M12` on `sd:/` or `flash:/` starts instead of the menu |

It takes effect after **Exit → Save and restart** (or, saved, at the next
power-on).
With a program there is **no boot menu and no way into Setup** on the
MZ-800 any more — the page says "No boot menu after restart!". Press `DEL`
on the row before saving to undo it; afterwards remove the `image=` line
of `[sramdisk]` on a PC.

Two keys of the SRAM card that do nothing while it holds a program would get
in the way of the menu, so going back to **Boot menu** or **File explorer**
looks after them: an `allow_boot=false` is taken out with the same change,
and with `in_ram=true` (**Copy into RAM**) the change is refused if the copy
does not fit ("Needs 24K of RAM, has 10K").

## Config

Where the settings are kept, and whole sets of settings to go back to. The
page works like the others: what you do here is a change that waits for
[Save](#saving), and *Discard changes* or RESET drops it.

```
Settings stored on      sd:/
Load previous settings
Load default settings
Check for problems

sd:/mzpico.ini
CR: flash:/
```

| Row | What `CR` does |
|-----|----------------|
| **Settings stored on** | Switches between `sd:/` and `flash:/`: the next save writes `mzpico.ini` there. Until then the page shows the file still in use ("Until you save: sd:/") and `Config` has a star |
| **Load previous settings** | Loads `mzpico.bak`, the settings from before the last save |
| **Load default settings** | Loads the built-in [default file](configuration.md#the-default-file). Your WiFi network and its password are kept |
| **Check for problems** | Looks for mistakes in the `mzpico.ini` the card will use at its next start - with your unsaved changes, and in the place they will be saved to - without changing anything: a list of problems, or "No problems found" |

**Loading** replaces everything Setup shows; if you have unsaved changes it
asks "Replace your changes? Y/N" first. The pages that differ from the saved
settings get their star, so you can look at them, change more, save or
discard. Loaded settings **do not act at once**, also not sound, drives, the
time zone and WiFi: they are used after the next start of the card, so
choose **Exit → Save and restart**. (What you change yourself afterwards acts at once as
always.) If you only save, the Exit page reminds you - "The loaded settings
are used after a restart" - and until then a RESET of the MZ-800 keeps the
drives as they were: the disk, write protection and folder format they had,
or those you chose yourself on the Drives page. WiFi stays on its network too.

**Previous settings.** Every save in Setup keeps the file it replaces as
`mzpico.bak` next to `mzpico.ini`, one generation. Loading it and saving makes
the settings you had until then the previous ones: doing it again goes back
and forth. Without a `mzpico.bak` on the volume in use the row is yellow
("No mzpico.bak on sd:/"). The explorer's "add to boot menu" does not make a
backup, so the last one from Setup stays.

**The place.** The card reads `sd:/mzpico.ini` first when it starts, and
`flash:/mzpico.ini` only without it. Therefore:

- `sd:/` → `flash:/`: the save writes the file on `flash:/` and then renames
  the one on the SD card to `mzpico.bak`. If that rename fails (a
  write-protected card), the message is "sd:/ ini could not be moved": the
  new file is on `flash:/`, but the card goes on using the one on `sd:/`.
  Your changes are still in memory: unlock the card and save again, or
  choose `sd:/` again.
- `flash:/` → `sd:/`: the file on `flash:/` stays where it is, as a reserve
  for a start without the SD card.
- A `mzpico.ini` that is already in the new place becomes the `mzpico.bak`
  there, even if it is older than your settings. With none there, the
  save makes no new backup; a `mzpico.bak` that is there already stays, and
  is what *Load previous settings* reads.
- **Right after a move, "Load previous settings" goes further back than you
  may expect.** It always reads the `mzpico.bak` of the volume in use, and
  that is an older one: after `sd:/` → `flash:/` → `sd:/` it holds the settings
  from when you left the SD card, not those you had on `flash:/`. From the
  next save on it is the state before that save again.
- An SD card with a `mzpico.ini` of its own takes over: with your settings on
  `flash:/`, the card uses the one on that SD card at its next start, and
  the first row shows `sd:/`.
- Without an SD card, `sd:/` is not offered ("No SD card").

### Problems in the configuration

Saving and restarting (on the [Exit](#exit) page) show the list by
themselves when there is something to say:

- **ERROR** (red): the card will not start, or the boot menu — and with it
  Setup — would be gone. The question is then "Save anyway?" (or "Restart
  anyway?") and `CR` means **no**; only `Y` goes on.
- The others are warnings: the card starts, but a device, an image or a
  setting is skipped or ignored. `CR` or `Y` goes on, `N` or `ESC` does not.
- After a **no** nothing is written and your changes are still there.

Each problem names the `[section]` and the key, and says in two lines what is
wrong and what the card does about it. `Up`/`Down` scroll a longer list; at
most 16 are listed, errors first. Under *Check for problems* the same list has a
cursor: `CR` opens that section's settings (as in
[All settings](#all-settings)), and
when you come back the check runs again.

What it looks for: lines the card cannot read, wrong port lists, two devices
on one port, unknown sections and keys, values out of range, images and
folders that are not there, devices this board does not have, and devices that
do not fit in RAM. For the RAM disks its answer is the same as *Fits?* on the
[RAM disks](#ram-disks) page; for the other devices it is an estimate.

![Setup: the Config page](../resources/screenshots/settings-config.png)

## RAM disks

The card's two RAM disks in plain words: the **MZPico RAM disk** (`pico_rd`,
every board; BASIC and the PicoRD builds of programs use it) and the **paged
RAM disk** (`ramdisk`, MZ-1R18 style, Deluxe boards). In the page list it is
`RAMdisk`.

![Setup: the RAM disks page](../resources/screenshots/settings-ramdisks.png)

```
RAM disks (after a restart)
MZPico RAM disk    on
  Size      64K
  Storage   a file
  Image     flash:/pico_rd.i
  Read only no
  Fits?     yes
Paged RAM disk     off
```

`CR` enters the page; `CR` on a row changes it, `DEL` puts it back to the
default. Everything here applies after **Exit → Save and restart**.

| Row | What it does |
|-----|--------------|
| **MZPico RAM disk** / **Paged RAM disk** | Switches the disk on or off. A disk that is not in `mzpico.ini` yet is added: the MZPico RAM disk as a 64K file on `flash:/` (as the default configuration has it), the paged disk as 64K in RAM — or in a file when RAM is short. A disk that is off keeps its rows (yellow), so you can set it up before switching it on |
| **Size** | `CR` steps through 64K, 128K, 256K, 512K, 1M — a disk in RAM has 64K and 128K only, and sizes that cannot fit are skipped. The paged disk works in 64K pages: 64K is the classic MZ-1R18, software that switches pages needs 128K or more |
| **Storage** | Where the content lives: **RAM** (fast, empty after power-off), **a file** (kept; slower), or **image+RAM (cow)** — an image in the internal flash read at full speed, with the changes kept in RAM: the way to a large, fast disk ([COW RAM disk](ramdisk-cow.md)). `CR` takes the next one and fills in what it needs (the image `flash:/pico_rd.img` or `flash:/ramdisk.img`, a size), so nothing has to be typed |
| **Image** | The file behind the disk: `CR` opens the [file picker](#the-file-picker) (`F2` types the name of a file that does not exist yet; the card creates it). Picking an image that exists sets the size to the image's. `DEL` = no image: the disk goes back to RAM. For image+RAM the file must be on `flash:/` |
| **Read only** | Write protect: the MZ-800 cannot change the disk |
| **Fits?** | Whether the card can hold this at the next start: **yes**, **maybe not**, or **no** with the reason. The two lines under the list give the numbers: `RAM: needs 74K, has 168K` and `flash:/ needs 448K, has 1.0M` |
| **Advanced...** | *(image+RAM only)* The pool size in KB (RAM for changed blocks), learning (`auto`, `true`, `false`, `frozen`), "Learned after" and "Stop after" (starts), and **All its settings...** for the fine tuning |

**Fits?** matters because a device whose buffers do not fit in the Pico's
RAM is **skipped** when the card starts — and a disk that only just fits can
take the RAM a later device needs. So:

- A change that surely does not fit is **refused**, with the numbers
  ("Needs 128K of RAM, has 100K", "flash:/ needs 960K, has 600K").
- Near the RAM limit (within 8 KB) the change is made and you are told:
  "Set, but it may not fit".
- 16 KB of the image's volume are always kept free, and "has" does not count
  them: saving any setting needs room for a second copy of `mzpico.ini`. A
  second image that is still to be created is taken into account too.
- "RAM … has" is measured now: the free memory plus what the RAM disks hold
  at the moment. It is right as long as the rest of the configuration stays
  as it is — after switching other devices on, or mounting folders as
  floppies, restart and look again.
- On a Pico W a disk in RAM also leaves less room for programs started from
  `cloud:/`. A file or image+RAM costs far less RAM than its size.
- Only one disk can use image+RAM, and a new 1M image nearly fills the
  1.1 MB of a 2 MB Pico's `flash:/`.

Creating a large image file takes the card a while at the next start (once);
an image+RAM image is created at once.

The page shows the first `[pico_rd]` and the first `[ramdisk]` section; more
of them, the I/O ports and every other key are on [Devices](#devices), in its
per-device pages and [All settings](#all-settings). Those do not check the fit.

## Devices

Which devices the card emulates and on which I/O ports — an advanced page:
the defaults are what MZ-800 software expects.

![Setup: the Devices page](../resources/screenshots/settings-devices.png)

```
Device             On  Port
SRAM card (boot)   on  0xF8
MZPico RAM disk    on  0x45
Menu and explorer  on  0x50
Floppy drives      on  0xD8
Quick Disk         on  0xF4
SN76489 sound      on  0xF2
8253 beeper        on  fixed
Paged RAM disk     off 0xE9
```

One row per device section of `mzpico.ini`, in the file's order (a second
device of a type shows as "Floppy drives 2" for `[fdc2]`), then the device
types the file does not have: those are simply **off**, and switching one on
adds its section. Devices that are off are shown in yellow. A device this board
cannot run shows `(Deluxe)` and cannot be changed. Below the list: the
section name and all the ports of the selected device.

`CR` on a device opens it:

| Row | `CR` |
|-----|------|
| **Switched on** | Switches the device on or off (`enabled`). `[pico_mgr]` and `[sramdisk]` stay on: "Needed for the menu". A RAM disk that is not in the file is added as the [RAM disks](#ram-disks) page adds it: the MZPico RAM disk as a 64K file on `flash:/`, with the same check that it fits |
| **Base port** | Type the first I/O port (`0xB8`; `0x` = hex). `DEL` puts the default back. The beeper has fixed ports; a device with `read_ports`/`write_ports` lists is edited with *All its settings...* |
| **All its settings…** | Every key of the device's section (images, write protection, …), as in [All settings](#all-settings) |

Every change takes effect after **Exit → Save and restart** ("Set:
save+restart on Exit"). The last row, **All settings (expert)...**, opens
[everything in `mzpico.ini`](#all-settings).

### The SRAM card's own rows

The SRAM card — the device that starts the boot menu — has four more rows
between **Base port** and **All its settings…**:

```
[sramdisk] SRAM card (boot)
Switched on        yes
Base port          0xF8
Boots at start     yes
Read only          yes
Copy into RAM      no
Size               11914 B
All its settings...
```

| Row | `CR` | `DEL` |
|-----|------|-------|
| **Boots at start** (`allow_boot`) | Stays on while the card's image is `@menu` or `@explorer`: "Without it: no menu, no EB". Off, the card no longer answers the ROM when it looks for an SRAM card, so the menu would not start any more — not at power-on, not after reset, not with the monitor's `EB` — and Setup could not be reached to switch it back. With an image file of your own (no menu to lose) `CR` switches it. If `mzpico.ini` already has `allow_boot=false`, the row shows "no" with "OFF: no menu, no EB!" and `CR` or `DEL` switches it back on. [All settings](#all-settings) still writes the key without asking | back to yes |
| **Copy into RAM** (`in_ram`) | The card serves `@menu` (or `@explorer`) from a copy in RAM instead of from the firmware. That is what makes it writable — for programs that write to an SRAM card, such as the monitor's `ES` command (it copies a program from tape to the card). It costs the image's length in RAM (12 KB for the menu, 22 KB for the explorer); the help line shows it against what the card has: "RAM: needs 12K, has 149K" | back to no |
| **Read only** (`read_only`) | "no" lets the MZ-800 write to the RAM copy. It counts only with **Copy into RAM**: without the copy the card is read only whatever the file says, and the row is locked ("First: Copy into RAM = yes") | back to yes |
| **Size** | Not a setting: the card is as long as its image, and the row shows how many bytes a program on it can have. The firmware does not use `size` while the card has an image; if the file has the key, `DEL` takes it out | removes an unused `size` |

Making the card writable is therefore two steps — **Copy into RAM** yes
("Set. Next: Read only = no"), then **Read only** no — and *Save and
restart*. A program stored on it is what the MZ-800 boots at
the next reset, instead of the menu; the menu is back when the card starts
again (power-on, or Exit → Restart the card), because the copy is made
anew. The room is the image's: with `@menu` a program of up to 11.9 KB.

**RAM check.** The copy is checked like a RAM disk on the
[RAM disks](#ram-disks) page: the free RAM now, plus what the RAM disks and
the card's own copy hold today, minus what the switched-on RAM disks take.
What surely does not fit is refused with the numbers ("Needs 22K of RAM,
has 12K"); within 8 KB of the limit it is accepted with "Set, but it may not
fit" — then check that every device still starts after the restart.

With an image **file** (`image=sd:/program.mzf`, set in All settings) the card is
read only and served from the file: **Read only** and **Copy into RAM** are
locked and say why. A key the file has but the card does not use shows "In
the ini, not used: DEL".

**Port check.** Switching a device on, or moving it, is refused when it
would land on a port another switched-on device uses — "Port 50 is used by
pico_mgr" — because of two devices on one port only the first answers
reads, both get every write, and a third is not connected at all. The one
intended sharing is allowed: the SRAM card and the paged RAM disk both
listen for the reset strobe (a read of `0xF8`). Also refused: a port so
high that the device's ports would pass `0xFF`, and moving the SRAM card
away from `0xF8` (the ROM only looks for it there — the menu would not
start). A device that is switched off can be moved anywhere; the page then
says "Set, but fdc uses D8", and switching it on is refused until the
ports are free.

[All settings](#all-settings) writes the same keys without refusing: there a
clash is only reported ("Set, but fdc uses D8").

### All settings

Every `mzpico.ini` setting, edited on the MZ-800: the last row of Devices.

1. `CR` on it lists the sections of the ini, marked "(switched off)",
   "(unknown type)" or "(other board)" where that applies, followed by
   **Add a section…**.

   ![Setup: the section list](../resources/screenshots/settings-options-sections.png)

2. `CR` opens a section: the keys its device knows, each with its value or
   (yellow) its default; below the list the full value and a one-line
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
- *(Pico W)* `[cloud]` has one password row, `wifi_password`. A stored
  password shows as `********` whichever way the file holds it; the stored
  text is never sent to the MZ-800, so `CR` starts with an empty field. A
  password typed there (8–63 characters) is saved scrambled, as
  `wifi_password_enc`; `DEL` removes the stored password. It is used at the
  next start — the WiFi page changes the network at once. On a board
  without WiFi a password found in the ini is masked the same way; `DEL`
  removes it, typing one is refused ("WiFi needs a Pico W").

The key list with types, ranges and defaults comes from the firmware, so it
always matches the firmware version — see [Configuration](configuration.md).

![Setup: editing a section](../resources/screenshots/settings-options-keys.png)

## Receive

*(Pico W)* Files from a PC onto the SD card or the internal flash, over
WiFi: the card stays in the MZ-800, and the PC needs only a browser.

![Setup: the Receive page, waiting for files](../resources/screenshots/settings-receive.png)

1. **Into** is the folder the files go to. `CR` opens the list of folders:
   go into one and pick `<this folder>`, or press `F1` with the cursor on
   it. `DEL` goes back to the SD card's root (without an SD card: `flash:/`).
2. Go to **Start**, press `CR`, then `Y`. The page shows a four-digit code:
   `Code 4567: waiting`.
3. On the PC open the address the page shows (or `http://mzpico.local`),
   choose **Send files**, type the code and drop the files on the page (or
   pick them).
4. The MZ-800 shows how far each file is. `ESC` ends it.

![The web page that sends files to the card](../resources/screenshots/receive-page.png)

Good to know:

- The card takes files **only while this page is waiting for them**, and only
  with the code, a new one at every start. Ten wrong codes end it.
- A file that exists already is replaced only after the browser has asked
  you. A file that is in use (a mounted disk image) is refused, and so is
  replacing files in a folder a drive shows as a disk: eject it first
  ([Drives](#drives)).
- A file gets its name when all of it has arrived. If the connection breaks
  or you press `ESC`, nothing of it stays and the old file is untouched.
- Letters with accents lose them in the file name, and characters the card
  cannot use become `_`.
- An `mzpico.ini` sent this way counts after **Restart the card**
  ([Exit](#exit)). It cannot be replaced while Setup has unsaved changes.
- Your network carries the files unencrypted, as it does everything the card
  sends and receives.

## Update

Installs another firmware version from the SD card, without a PC; the files and settings on `flash:/` and `sd:/` stay. A Pico W can
also [download it](#downloading-it-pico-w).

![Setup: the Update page](../resources/screenshots/settings-update.png)

1. Copy the release's `.uf2` for **your** board, flash size and Pico
   ([which file](getting-started.md#firmware-files)) to the SD card.
2. *File*: `CR` and pick it. The card reads the whole file and checks that it
   is complete and made for this very board; anything else is refused, and so
   are the flash formatter and firmware from before v0.8.0, which does not
   say what board it is for.
3. The page shows the running and the new version. *Install*, `Y`.
4. **Do not switch off.** The screen counts the seconds; it should take well
   under a minute. Then the new firmware answers, the Card page shows its
   version and the line *Update: installed*, and any key leads to the boot
   menu.

The way back to an older version is the same, as far back as v0.8.0.

*Signature* says where the file comes from:

| Signature | |
|-----------|---|
| `good` | An official release, unchanged |
| `none` | Your own build, or a release that was not signed. *Unsigned file!* - install it only if you trust where it is from |
| `NOT VALID` | Signed, but changed since, or signed by somebody else. Do not install it unless you know why |
| `not checked` | The running firmware has no key to check signatures with |

Unsaved changes have to be saved or discarded first: the card restarts.

### Downloading it (Pico W)

Needs WiFi and an SD card with some 2 MB free. The card never looks for a new
version by itself.

1. *Latest*: `CR` asks `api.mzpico.com` for the latest release. The request
   says which board it is for, nothing else.
2. *Download* appears when that is newer than the running version: `CR`, `Y`.
   The file goes to `sd:/mzpico-update.uf2` and is checked; `ESC` (hold it for a
   moment) stops it. Nothing is installed yet.
3. *Install*, as above.

A downloaded file is refused, and deleted, unless its signature is good and it
is the version that was offered.

### If something goes wrong

**If the power fails** while the firmware is being written, the card has no
firmware for the moment: the MZ-800 starts without the boot menu. Nothing on
`flash:/` is lost. Connect the Pico to a PC - it shows up as the `RPI-RP2`
drive by itself - and copy the same `.uf2` onto it, as in
[Flashing](getting-started.md#flashing). When the line on the Card page says
*not done*, nothing was changed and the old firmware runs.

## Exit

The last page, and the only way out of Setup. `ESC` in the page list leads
here; nothing happens until you press `CR` and pick a row. With unsaved
changes:

![Setup: the Exit page with unsaved changes](../resources/screenshots/settings-exit.png)

```
Unsaved changes on the pages
marked with * in the list.

Save and exit
Save and restart
Save
Discard changes
Exit, do not save

Devices, RAM disks and ports
change with a restart.
```

| Row | What it does |
|-----|--------------|
| **Save and exit** | [Checks the configuration](#problems-in-the-configuration), writes `mzpico.ini`, goes to the boot menu |
| **Save and restart** | The same, then restarts the card so that everything takes effect, and returns to the boot menu after a few seconds. No power cycle |
| **Save** | Writes `mzpico.ini`; Setup stays open |
| **Discard changes** | Back to what `mzpico.ini` says, after `Y`; Setup stays open |
| **Exit, do not save** | Drops the changes, goes to the boot menu |

After *Save* and *Discard changes* the cursor is back in the page list, and
the page says what was done; the same after a save that failed. `N` to
"Discard changes?" or "Save and restart?" stays on the row; `N` to "Save
anyway?" gives the save up and goes back to the page list, so that you can
mend what the check found.

Without unsaved changes there are two rows: **Exit to the boot menu** and
**Restart the card** (which checks the configuration first). After saving
[loaded settings](#config) the page says "The loaded settings are used after
a restart" and *Restart the card* comes first.

If the screen freezes after a restart, press RESET: the card is up by then.

## The file picker

`CR` on a path key (`image_disk1`, `image`...) opens a small browser of
`sd:/` and `flash:/` instead of a text field. It starts in the folder of the
current value with the cursor on it; a key without a value starts where you
picked last. Only what the key can use is listed: DSK images for a floppy
drive, MZQ for the Quick Disk, MZF programs (and `@menu`, `@explorer`) for
the SRAM card, any file for a RAM disk image. Folders are always listed, in
yellow, with a `/`; the first line says what can be picked, the second where
you are.

![Setup: picking a disk image](../resources/screenshots/settings-picker.png)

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
