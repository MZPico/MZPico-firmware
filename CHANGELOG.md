# Changelog

All notable changes to the MZPico firmware.

## Unreleased

### Fixed

- **A double reset press could overrun a stack on Pico W.** The reset escape
  hatch (second press within 3 s: flush everything, reboot) did its 2 KB of
  work in the interrupt, on top of whatever the WiFi side was doing; deep in
  a web or cloud request the two did not fit into 4 KB and the flush wrote
  into the other core's stack. It now starts from the top of the stack - it
  ends in a reboot and nothing it interrupted runs again.
- **"Out of memory" on a cloud listing** (Pico W with a COW RAM disk), two
  causes. Setup's Receive kept its 16 KB buffer after it was ended, until the
  next Receive or reset: the buffer goes back as soon as Receive is over. And
  a listing took its two blocks of memory in an order that could fail with
  enough memory free, in two pieces: also right after power-on.

### Web interface (in work, Pico W)

- **Setup in the browser, first part (#91).** A **Setup** tab beside Status
  shows the card's settings pages - Card, Sound, Drives, RAM disks, Menu,
  Config, Devices and every section's keys - with the rows the MZ-800 shows
  and a control beside each: change a switch, type a value, open a sub-page,
  add or remove a key; Save and Discard as on the MZ-800. It works while the
  MZ-800 is in the menu, the explorer or Setup. Save runs the card's check of
  the settings first and asks about what it finds. One editor at a time: the
  browser holds Setup only while it has unsaved changes - then the MZ-800's
  Setup, "add to boot menu" and mounting a disk from the explorer answer
  "Setup is open in a browser"; while Setup is open on the MZ-800 the browser
  can look and not change. WiFi, Clock,
  the sound sliders, Receive and Update stay on the MZ-800 for now.
- **A first page in the browser (#90).** `http://<address>` now opens the web
  interface: setting the password (with the code of Setup → Receive), logging
  in, and a **Status** section that shows what the MZ-800 is doing, what is
  in the drives, the WiFi signal and the card's version, free memory and
  stack use - live, also while a program runs. The page that sends files is
  at `/send` and linked from there; it still needs only the code.
- **`http://mzpico.local`** finds the card by name (mDNS) on systems that
  support it; Setup's Receive page shows it under the address. Two cards on
  one network share the name for now.
- **The card's web server moved to port 80 and checks who asks (#89).**
  Open `http://<address>` - no `:8080` any more (8080 still answers in this
  release). Calls of the REST API now need the header `X-MZPico: 1`, must
  address the card by its own address or name, and requests that change
  something are `POST` only (`/api/ramdisk/clear`, `/api/command`): a web
  page of another site, open in a browser on your network, can no longer
  talk to the card. **Scripts that call the API need the header added.**
- **A password for the web interface (#89).** Calls that change something
  need a session now. The password is set from a PC with the code that
  **Setup → Receive → Start** shows (`scripts/mzpico_web.py <address> pair
  <code> <password>`), so only someone at the MZ-800 can set or replace it;
  it is never sent to the card, only a hash. Set it before sending files in
  that Receive session, on a network you trust: plain HTTP, see
  `docs/cloud.md`. Reading the status and receiving files work as before.
- **The card works for a web request only when the MZ-800 asks it to (#99).**
  A new Unicard command, IDLE, sent by the menu, the explorer and Setup while
  they wait for a key; inside it the card runs one slice of a waiting job.
  Nothing is done behind a running program's back. No web function uses it
  yet in a normal build.
- **One editor at a time (#88).** Setup's unsaved changes have an owner:
  Setup on the MZ-800 or a browser. While a browser has them, the MZ-800's
  Setup and the explorer's "add to boot menu" answer "Setup is open in a
  browser"; a forgotten browser tab gives them back after ten minutes.

### Internals

- **Room for new features (#73).** Setup and BASIC are kept packed inside the
  firmware and unpacked while the MZ-800 loads them: 28 KB of flash freed on
  every board. Menu and explorer stay as they were.
- **Room for new features (#71).** Code that is not on the Z80 bus path
  (filesystem, SD and WiFi drivers, USB, folder mounts, cloud, NET) is now
  built for size: the Deluxe W image is 82 KB smaller. The bus loop and the
  port handlers themselves are compiled exactly as before; what they call
  with the Z80 held (file reads and writes, folder-mount saves) is among the
  code now built for size.
- **Room for new features (#72, Pico W).** The WiFi chip's firmware is kept
  packed (225 KB as 143 KB) and unpacked while it is uploaded to the chip at
  WiFi start: 82 KB of flash freed on Pico W boards.

## v0.8.0 — 2026-12-28

### Highlights

- **"Settings" is now "Setup", and it works like the setup of a PC.** It is
  still on **`S`** in the boot menu. Changes stay in memory until you save them
  on the new **Exit** page; a `*` marks every page with unsaved changes, and
  *Discard changes* takes them back.
- **Pages instead of ini keys:** new pages for **Drives**, **RAM disks**, the
  **boot menu** and **Devices**, with a **file picker** for disk images,
  folders and programs. Every other key of `mzpico.ini` is still there under
  Devices → *All settings (expert)*.
- **Safer changes:** the card checks the configuration before it saves and
  names the problems, keeps the previous file as `mzpico.bak`, and can load the
  previous or the default settings.
- **Updates without a PC:** from this version on, the card installs new firmware
  from the SD card. A Pico W can also download it.
- **Files from the PC over WiFi** (Pico W): drop them on a web page while the
  card stays in the MZ-800.
- **The WiFi password is no longer stored in plain text** (Pico W).
- **A full `flash:/` is handled properly:** Setup says so instead of "Disk
  error", no change is lost, and a RAM disk image that does not fit no longer
  fills the volume.

### Before you upgrade

- **This version still has to be installed over USB**, as before. The next ones
  can be installed from Setup.
- **Your `mzpico.ini` keeps working**, there is nothing to change. No format is
  needed from v0.6.0 or newer. A 2 MB card with a release older than v0.6.0
  needs `mzpico_format_2m` once; it erases `flash:/`.
- **Going back to v0.7.0 or older (Pico W):** those versions cannot read the
  scrambled WiFi password. Enter it again there, or put `wifi_password=` back
  into the ini.
- **An SD card moved to another MZPico** needs the WiFi password entered once
  on that card.

### Setup in detail

| Page | Boards | What it does |
|---|---|---|
| **Card** | all | Firmware, board, flash and SD card information. |
| **WiFi** | Pico W | Pick a network and connect. New: `A` = the server for NET games (*Relay host*, *Relay port*) |
| **Sound** | Deluxe | Volume and stereo position, heard at once |
| **Drives** | all | A disk image or a folder for floppy drives 1-4 and the Quick Disk, folder format, write protection; in the running drive at once |
| **RAMdisk** | all | Size, storage (RAM, a file, image+RAM) and image of the RAM disks; *Fits?* says whether the card has room |
| **Clock** | all | Date, time, time zone, NTP server |
| **Menu** | all | Your own boot menu entries: add, rename, change the key, move, remove; what starts at power-on |
| **Config** | all | Where the settings are stored, previous settings, default settings, *Check for problems* |
| **Devices** | all | Devices on or off and their ports; the SRAM card's options; *All settings (expert)* |
| **Receive** | Pico W | Files from a PC over WiFi |
| **Update** | all | Another firmware version, from the SD card or (Pico W) over the air |
| **Exit** | all | *Save and exit*, *Save and restart*, *Save*, *Discard changes*, *Exit, do not save* |

- **Exit is the only way out.** `ESC` in the page list moves to that page
  ([#57](https://github.com/MZPico/MZPico-firmware/issues/57)).
- **Sound, drives, the time zone and WiFi act at once.** *Discard changes*,
  RESET or a power-off brings the saved values back. Devices, ports and RAM
  disks change with *Save and restart*.
- **Config** ([#59](https://github.com/MZPico/MZPico-firmware/issues/59)):
  *Settings stored on* moves `mzpico.ini` between `sd:/` and `flash:/` with the
  next save. *Load previous settings* and *Load default settings* are unsaved
  changes like any other, so you can look at them first. The default settings
  keep your WiFi network. They replace the copy, swap and "Default settings"
  actions of v0.7.0.
- **Check for problems**
  ([#32](https://github.com/MZPico/MZPico-firmware/issues/32)) finds unreadable
  lines, wrong port lists, two devices on one port, unknown sections and keys,
  images that are not there, and devices that do not fit in RAM. `CR` on a
  problem opens its settings. The same check runs when you save.
- **Drives** refuses an image or folder that another drive already holds.
  The explorer's `F3` still mounts a disk only until the next RESET.
- **Menu:** a saved change shows in the boot menu without a restart. When you
  move an entry, comments and blank lines in the ini stay as they are.
- **Devices** refuses a port that another switched-on device uses.

### Updating the firmware

- **From the SD card, every board**
  ([#62](https://github.com/MZPico/MZPico-firmware/issues/62)): copy the `.uf2`
  file to the card, then Setup → **Update**, *File*, *Install*. The file is
  checked first: it has to be complete and made for your board. Your files and
  settings stay.
- **Over the air, Pico W**
  ([#63](https://github.com/MZPico/MZPico-firmware/issues/63)): *Latest* asks
  for the newest release and *Download* gets it. The card never asks by itself,
  and it refuses a download without a valid MZPico signature.
- **Unsigned files** from the SD card, such as your own builds, can be installed
  after a warning.
- **If the power fails during the installation**, the Pico shows up on a PC as
  `RPI-RP2`: copy the `.uf2` onto it. Nothing on `flash:/` is lost.
- Versions older than v0.8.0 can only be installed over USB.

### Receiving files over WiFi (Pico W)

- Setup → **Receive** ([#66](https://github.com/MZPico/MZPico-firmware/issues/66)):
  pick a folder and press *Start*. Open the address it shows in the PC's
  browser, type the four-digit code and drop the files on the page.
- The card takes files only while that page waits. It asks before a file is
  replaced, and a transfer that breaks off leaves nothing behind.

### WiFi password

- It is stored as `wifi_password_enc`, scrambled with a key made from the
  Pico's unique ID, and shown as `********`. A plain `wifi_password=` still
  works, and Setup replaces it when it is opened.
- **It protects** a shared or lost `mzpico.ini`, SD card or Setup screenshot.
  **It does not protect** against someone who has the card itself, or the ini
  together with the *Pico ID* of the Card page.

### Fixed

- **Boot menu, `C` (cassette):** the prompt was written into the menu ("Make
  ready CMTico"). Now the screen is cleared first. Since v0.4.0.
- **Memory corruption was possible on deep storage operations**, such as
  mounting a folder while the previous one still had changes to write: they
  needed more than the 4 KB of stack a core has. They need much less now, and
  reading `mzpico.ini` at the start has a stack of its own
  ([#46](https://github.com/MZPico/MZPico-firmware/issues/46)).
- **A power-off while `mzpico.ini` is saved** leaves a complete file in every
  case, as `mzpico.ini` or `mzpico.bak`
  ([how to recover](https://github.com/MZPico/MZPico-firmware/blob/main/docs/troubleshooting.md)).
- **A RAM disk image that does not fit** is no longer written until the volume
  is full: the room is checked first, and 16 KB of `flash:/` stay free.
- **"Access denied" when changing a setting** in a section with many blank
  lines of an ini with LF line ends; and an ini could grow past the 16 KB the
  card can read.
- **RESET during a save into a mounted folder** drops the unfinished directory
  also when the explorer or Setup had mounted that folder.
- **`[sramdisk]` with an empty `image=`** stopped the card at the start; it
  now means the boot menu
  ([#35](https://github.com/MZPico/MZPico-firmware/issues/35)).
- **`EB` after `ES`** in the monitor ended in a checksum error on the read-only
  SRAM card ([#49](https://github.com/MZPico/MZPico-firmware/issues/49)).

### Other changes

- **Explorer:** `F1` shows the file only (firmware version and IP address are
  in Setup). `F3` and "add to boot menu" say where to keep or edit the entry.
- **Documentation:** a full [Setup guide](https://github.com/MZPico/MZPico-firmware/blob/main/docs/settings.md)
  with new screenshots.

<details>
<summary><b>For developers</b></summary>

- `FORM` 0xB2: the card composes Setup's pages and the Z80 shows and edits
  them. Ops: page list, rows, field, set, directory (the file picker), SAVE and
  DISCARD ([docs/unicard.md](https://github.com/MZPico/MZPico-firmware/blob/main/docs/unicard.md#the-draft),
  `src/setup_form.hpp`). A new page costs nothing on the Z80.
- `INICHECK` 0xB3: checks the `mzpico.ini` the next start will load, including
  unsaved changes
  ([records](https://github.com/MZPico/MZPico-firmware/blob/main/docs/unicard.md#inicheck-0xb3)).
- `INIDEFAULT` 0x94 is gone. `WIFISTATUS` 0x93 has a flags byte after the SSID
  (bit 0: the stored password is unreadable). Passwords are masked in
  `INI` 0x9F and `GETCONFIG`.
- Stack high-water marks of both cores: `"stack"` in `GET /api/heap` (Pico W)
  and `CARDINFO` bytes 62/63 (every board; `tests/make_stktest_mzf.py`). Budget
  and rules: `docs/design/core-stacks.md`, tool: `scripts/stack_depth/`.
- One port table (`src/dev_ports.cpp`) for boot, the Devices page and the
  check. The WiFi password: ChaCha20 with a keyed BLAKE2s check value
  (`src/wifi_secret.hpp`).
- Firmware images carry a record of their board and version, and an ECDSA P-256
  signature
  ([docs/design/firmware-update.md](https://github.com/MZPico/MZPico-firmware/blob/main/docs/design/firmware-update.md)).
  Receiving files: `docs/design/receive-files.md`; `curl -T` works too.
- Every push builds all five variants and shows the room left in the flash
  ([#68](https://github.com/MZPico/MZPico-firmware/pull/68)).
- New host tests: `fw_update`, `receive`, `ini_check`, `flash_full`, `sram_probe`, `core_stack`,
  `wifi_secret`, and Setup's pages and unsaved changes in `unicard_sim`.

</details>

## v0.7.0 — 2026-12-21

### Added

- **Settings** (`S` in the boot menu): a new embedded program, `@setup`
  (like the explorer, so it can grow without slowing the menu's boot),
  in the explorer's style: page list on the left, the page on the right,
  its keys in the footer, ESC back to the menu. An ini `[menu]` entry
  `key_s` keeps the S key (Settings is then not shown).
  - **Card** (every board): firmware, board, flash and CPU clock, the
    Pico's unique ID, uptime, free RAM, which `mzpico.ini` is in use, the
    flash:/ and sd:/ sizes and free space, and the SD card's identity from
    its CID register (maker, product, type, revision, serial, date).
  - **Clock** (every board): the date, time, time zone and where the time
    came from (NTP with its age, set by hand, not set), plus the NTP
    server on Pico W. CR enters the page, Up/Down picks an action, CR runs
    it: set the date and time (`YYYY-MM-DD HH:MM`), pick the time zone from
    a list (Central Europe, UK/Ireland, Western and Eastern Europe, Moscow,
    US Eastern/Central/Mountain/Pacific, Japan, UTC) or type a POSIX TZ
    string, and (Pico W) the NTP server.
  - **Config** (every board): which `mzpico.ini` is in use and which
    `mzpico.ini`/`mzpico.bak` files exist on sd:/ and flash:/. CR enters
    the page, Up/Down picks an action, CR runs it after a Y/N question:
    copy the config in use to the other volume (a copy already there is
    kept as `mzpico.bak`), swap `mzpico.ini` and `mzpico.bak` (undoable),
    write the built-in default settings (the current file kept as
    `mzpico.bak`), and **restart the card**: it flushes everything and
    reboots, reads `mzpico.ini` again, and the Z80 reloads the boot menu
    after ~2 s without a power cycle (if the screen freezes, RESET
    recovers: the card is up by then).
  - **Options** (every board): every `mzpico.ini` setting. CR enters the
    page; the sections of the loaded ini are listed (switched-off, unknown
    and other-board ones marked), CR opens one: the keys its type knows,
    each with its value or (dimmed) its default, the whole value and a
    one-line description of the selected key, then any keys the catalog
    does not know (raw). CR edits by type: on/off toggles, a choice steps
    to the next value (`auto` = the key omitted), numbers and ports are
    range-checked, text and paths are typed; DEL resets a key to its
    default (deletes it). "Add a key..." adds a raw one, "Add a
    section..." adds a device (`fdc2` for a second floppy controller) or
    [cloud]; DEL on a section removes it, with the comment block right
    above it. Nothing takes effect before "Restart the card".
  - **Sound** (Deluxe): the PSG volume and the pan of its tone 1-3 and
    noise channels, the beeper's volume and pan, as sliders (volume: a
    filled bar; pan: L..R with a centre mark). CR enters, Up/Down picks a
    slider, Left/Right moves it by 5 (SHIFT: 1; held, it repeats) and the
    card applies it at once (no restart); T plays a short test sound on that channel (the
    beeper rows: the monitor beep); leaving a slider saves it into
    `mzpico.ini`. Only the psg/ctc sections the ini enables are shown.
  - **WiFi** (Pico W): network, state, IP and REST port. CR scans and
    lists the networks heard (strongest first, signal bars, `open` for
    networks without a password; "Other network..." types a hidden one's
    name); the password is asked only for a secured one. The card leaves
    its network and joins the new one at once (no reboot), saves both into `[cloud]` of the
    `mzpico.ini` it booted from (sd:/ or flash:/), and the page waits for
    the outcome (the IP, `Failed`, or `Still connecting`; ESC stops
    waiting). Values with `;`, `#`, quotes or edge blanks are written
    quoted so they read back exactly.
  - Protocol: new `WIFISET` 0x9C (SSID, password), `CARDINFO` 0x9D
    (64-byte record, layout in `src/card_info.hpp`) and `WIFISCAN` 0x9E
    (async; then one 36-byte record per network: SSID, RSSI, auth bits,
    channel); `WIFISTATUS` appends
    the configured SSID after the IP address; `RESTART` 0x91 and
    `INIDEFAULT` 0x94 (volume) for the Config page, whose file presence
    comes in `CARDINFO` layout 2 (offset 54); `INI` 0x9F (mode byte +
    string; 112-byte records) for the Options page: 0 = the section types
    usable on this board, 1 = the catalog keys of a type (type, range,
    default, choices, description; `src/ini_catalog.cpp`), 2 = the
    sections of the loaded ini, 3 = the keys of one section, parsed on the
    card as iniparser reads them. `SETCONFIG` with key `*` and no value
    removes a whole section. `AUDIOSET` 0xB0 (section, control, value 0-100;
    control 0 = volume, then the device's pans: psg tone0..tone2, noise;
    ctc pan) for the Sound page - the MZPico extension codes continue at
    0xB0 (0x90-0x9F are full, NET uses 0xA0-0xA9).
  - Page order: Card, WiFi (Pico W), Sound (Deluxe), Clock, Config,
    Options - built at start from what the board has.
  - `CARDINFO` layout 3 adds the clock source
    (offset 56) and the seconds since the NTP sync (57); the date and time
    themselves go through the Unicard `RTCGETD/T` and `RTCSETD/T` commands
    only, byte for byte as the Unicard defines them (D,M,Y-1980 / H,M,S,
    binary, local time).
- **Real date and time** (the clock): the RP2040 RTC is the card's clock,
  for the Unicard RTC commands (Unicard software on the MZ-800 now reads
  the real time) and for **file dates**: files the MZ-800 saves on sd:/
  and flash:/ get the current date instead of none. The RTC keeps UTC and
  every read is converted to local time by the zone rules (a small POSIX
  TZ evaluator, `src/tz.c` - no newlib time functions), so summer time
  switches by itself. On Pico W boards the clock is set by **NTP as soon
  as WiFi connects** (first connect, reconnects, a network change from
  Settings) and re-synced every 6 hours, to within half a second;
  elsewhere set it in Settings. The RTC has no battery: the time is **lost
  when the card restarts** (power-off, "Restart the card", any reboot -
  NTP sets it again on Pico W); a Z80 reset keeps it. A new `[clock]`
  section, on every board: `timezone` (a POSIX TZ string, empty = Central
  Europe `CET-1CEST,M3.5.0,M10.5.0/3`; a zone the card cannot read falls
  back to it, shown on the Clock page) and `ntp_server` (Pico W; default
  `pool.ntp.org`, `off` = no sync). A zone change from Settings applies at
  once; a new NTP server, or a zone changed by switching or restoring the
  config file, at the next restart. RTCSET refuses a date that does not
  exist (30 February) or a FAT date cannot hold, and setting only the date
  keeps the running time (and only the time the date).

### Fixed

- psg: a negative `volume` or `*_pan` in the ini wrapped to 100 (`-5` was
  full volume); values are clamped to 0..100 before use.
- ctc: the beeper volume scales the output after the DC blocker, so a
  volume change while the line rests no longer clicks.
- **Pico W: cloud programs failed with "Out of memory" next to a COW RAM
  disk** (`[ramdisk] mode=cow`). A cloud file is downloaded whole into RAM
  before the Z80 loads it, and the firmware always asked for one 49 KB
  block; the COW pool (72 KB by default) left no block that large, so every
  cloud launch failed whatever the file's size. The download target is now
  the full 49 KB from the heap when available, else the heap's largest
  block topped up with free 1 KB slots borrowed from the COW pool (only
  empty slots, or ones identical to the image, never one holding a RAM-disk
  change; they return when the file is closed, before the program starts),
  else the largest heap block alone. A file too big for what is free now
  reports "Out of memory" instead of "Cloud file too large".
- **Pico W: cloud directory listings over ~11 KB failed** with "Cloud
  request failed": the listing never acknowledged the received data, so the
  TCP window closed and the server gave up.
- **NET: a match of three or more machines froze at its start** (Pico W).
  The card kept only 10 lines from the relay and dropped any more without a
  word; it empties them only when the Z80 issues a NET command, and the
  MZ-800 issues none while it draws a stage, so the other machines' first
  input lines overflowed it and the match waited for a frame that never
  completed (CONNECTION LOST after 10 s). Core 0 now stores what arrives in
  a 4 KB ring as it arrives, an input line as a 9-byte record instead of
  its ~60 characters (about 450 fit; a match start of four machines at
  delay 8 sends 68). Costs 2 KB of RAM.
- A line that still does not fit is no longer lost silently: the card
  reports the match DROPPED with error 11 at once and closes its socket.
  Only the current socket's losses count, and a DESYNC already reported
  stays DESYNC. A NETCREATE or NETJOIN that fails so (error 11) closes its
  socket too, leaving no room or member behind at the relay.
- **NET: CONNECTION LOST in the middle of a match** (Pico W). A line went to
  the socket in two writes, the WebSocket header and then the payload, and a
  failed write was ignored. When the link stalled for a moment (Wi-Fi, a
  retransmission) with a window of lines unacknowledged, the payload's write
  could run out of room after the header's had gone through. The header then
  stood alone in the stream, the relay read the next line as its payload and
  closed the socket. Each frame now goes in one write or not at all, and a
  line that does not fit waits in the queue, the lines behind it too, until
  the ACKs make room.
- NETLEAVE's `{"op":"leave"}` now reaches the relay: the socket was closed
  before the queued line went out. (The relays treat a closed socket as a
  leave, so nothing changed for the other machines.)
- After NETLEAVE, a reset or a DROPPED, a late line from the closed socket
  (a room or start) no longer brings its state back.
- NETCREATE or NETJOIN right after NETLEAVE no longer has its new socket
  closed by the LEAVE's close still pending.
- A NET command drains at most 64 input records or 11 relay lines while it
  holds the Z80, about what the old 10-line queue took at most; the next
  command takes the rest.
- The WebSocket upgrade request is sized for the longest path, host and
  User-Agent; one that would not fit is refused, never sent cut.
- Two races between the card's cores at NETCREATE or NETJOIN, while the
  old socket was still sending or receiving: the create or join line could
  be lost (or go out on the old socket), leaving the command pending for
  ever, and the outbound queue could read as full from then on; and a line
  the old socket lost could fail the new room with error 11. Each queued
  line now belongs to its socket, the create or join goes with the open,
  and only the current socket's losses count.
- A NETLEAVE could be lost between the cores, and the card then opened a
  socket for the room just left (NETLEAVE right after NETCREATE or
  NETJOIN, before the card had started that socket). And a NETLEAVE
  followed at once by NETCREATE or NETJOIN now sends its leave too.
- Explorer: adding a file to the boot menu (SHIFT+F5) refuses the key S
  too, like F, Q, C and M — an `S` entry hid Settings from the menu.

### Changed

- **`[ramdisk] mode=cow`: learn is on by default**, also for an image
  prepared elsewhere (before, only for one the card created). At the first
  boot the card appends its 512-byte trailer to the image file, and when
  the pool runs full it writes changed blocks back into the image instead
  of dropping the write — so software that fills the pool (Prince of Persia
  run twice across a reset reported "needs a 512 KB RAM disk") keeps
  working. **The image file changes**: set `learn=false` to keep a prepared
  image exactly as copied (the old behavior). A file longer than `size`
  stays plain cow unless `learn=true` (the trailer would overwrite the data
  past `size`).
- Pico W: the lwIP receive pool shrinks from 24 to 8 buffers and the TCP
  receive window from 8 to 4 segments, giving the heap 23 KB more (151 →
  174 KB on Deluxe W). Downloads may be slightly slower.
- Explorer F1 panel on WiFi boards: the card's IP address (REST API at
  `:8080`) and `Cloud max`, the largest cloud MZF loadable right now
  (protocol: `WIFISTATUS` 0x93 appends the IPv4 address; new `CLOUDMAX`
  0x9B).
- Explorer F1 panel: the firmware version (`Firmware: v0.7.0 Deluxe W`).
  The `REV` text gains a ` W` suffix on Pico W builds.
- Pico W: a `[cloud]` section with `wifi_ssid` and no `wifi_password` joins
  an open network (before, the card did not try to connect at all).
- Text fields (explorer rename, new folder, add to menu; Settings) type
  lowercase letters, SHIFT for uppercase (before: uppercase only), and
  scroll when the text is longer than the field.
- `/api/ramdisk` and `/api/heap` report `loaned`, the COW pool slots lent to
  a cloud download.
- The relay WebSocket's User-Agent is `MZPico/<version> netq/1` (was
  `MZPico`). The `netq/1` token tells the relay that the card keeps up
  without the Z80; the BomberNet relays pace their input lines to a card
  without it.
- **Documentation reorganised**: a short README and task-oriented pages
  under `docs/` (quick start, getting started, boot menu, explorer,
  common setups, Settings, devices, Wi-Fi and cloud, the full
  `mzpico.ini` reference, Unicard, building, troubleshooting), written
  Settings-first, with real screenshots; the design notes moved to
  `docs/design/`.

## v0.6.0 — 2026-11-20

> [!WARNING]
> **2 MB boards (every genuine Pico and Pico W): back up `flash:` before
> updating. The internal flash volume is reformatted.**
>
> v0.6.0 moves the 2 MB flash layout (the volume grows from 1024 to 1152 KB),
> so the old volume does not mount under the new firmware, and its files
> cannot be copied off after the update. Before flashing v0.6.0:
>
> 1. Power the MZPico from USB with the MZ-800 off. It appears as the
>    `MZ800PICO` drive.
> 2. Copy every file you want to keep: `mzpico.ini`, `mzpico.sav`, RAM disk
>    images (`pico_rd.img`, `mode=cow` images), MZF/DSK/MZQ files.
> 3. Flash `mzpico_format_2m_v0.6.0.uf2`, then the v0.6.0 firmware UF2.
> 4. Copy the files back.
>
> Keep a copy of `mzpico.ini` on the SD card. Until the flash is formatted,
> the MZ-800 boots only from `sd:/mzpico.ini`, and without it the card halts.
> 16 MB boards are not affected: their volume stays as it is.
>
> If you already flashed a v0.5.0 Pico W image (`mzpico_*_2m_w_v0.5.0.uf2`),
> the flash volume is already lost (see *Fixed*): just format and update.

Fixes the v0.5.0 Pico W images, which were too large, and gives 2 MB boards a
bigger `flash:` volume, enough for a 1 MB `mode=cow` RAM disk.

### Fixed

- **Pico W firmware overwrote the flash volume** (v0.5.0
  `mzpico_*_2m_w.uf2`): the images were 11-22 KB past the firmware region,
  over the volume's map sectors - the USB drive showed no medium and the
  `flash:` files were lost. The images are now ~240 KB smaller: the
  stringstream in the ini port-list parser pulled in libstdc++'s whole
  locale machinery (~200 KB), and the embedded menu/explorer images were
  linked twice (~33 KB). Every board's image shrank, the non-W ones from
  ~720 KB to ~400 KB.
- A firmware image that would reach into the flash volume now fails the
  build (link-time guard) instead of shipping.

### Changed

- **2 MB boards: `flash:` grows from 1024 KB to 1152 KB** (firmware region
  896 KB). A 1 MB learn RAM disk image fits with ~90 KB to spare. **A 2 MB
  card needs `mzpico_format_2m` once after the update** (it erases
  `flash:` - copy files off over USB before updating). Until then the
  volume does not mount: USB shows no medium, and the MZ-800 boots only
  with an `sd:/mzpico.ini` (without one the card halts). **Downgrading**
  a 2 MB card needs the old release's formatter, which erases `flash:`
  again: copy off what you added since the update first. Coming back to
  v0.6.0 after that needs `mzpico_format_2m` again - the firmware refuses
  to mount its own leftover map over the older volume rather than write
  through it. 16 MB boards keep their volume.
- New flash volumes are formatted without a partition table (superfloppy):
  the MBR layout wasted 31.5 KB before the volume.

## v0.5.0 — 2026-11-17

A fast, large RAM disk without an SD card: `mode=cow` serves a RAM-disk image
straight from the internal flash, keeps the bytes the Z80 changes in a small
SRAM pool, and can learn the image by itself. It works for `[ramdisk]`
(MZ-1R18, Deluxe) and `[pico_rd]` (every board). Software that streams from a
RAM disk, such as the Prince of Persia port, runs at about 3-4 wait states
instead of ~96 with a file-backed disk.

### Added

- **`mode=cow`** for `[ramdisk]` and `[pico_rd]`: the image is a file on the
  `flash:` volume, read through XIP; changed 1 KB blocks go to an SRAM pool
  (`cow_pool`, KB, default 72); a write of the byte the image already holds
  allocates nothing. The disk is a snapshot of the image at power-up; the pool
  survives MZ-800 resets and is cleared at power-up. One cow disk per card.
- **`learn`**: no prepared image needed. A missing image is created blank
  (no data written) and learned from what the software writes: when the pool
  is full, the least recently written blocks are written back into the image,
  in short bursts with the Z80 held in WAIT. States `learning`, `ok`,
  `frozen`; blocks that keep changing (scratch) are marked volatile and kept
  in the pool. Keys: `learn`, `learn_batch`, `learn_cap` (a wear cap, blocks
  an hour), `learn_converge`, `learn_sync`, `learn_sync_ms`,
  `learn_freeze_after`, `learn_reserve`. `POST /api/ramdisk/relearn`,
  `/freeze`, `/unfreeze`, `/clear`.
- **REST**: `GET /api/ramdisk` (the cow disk's state, pool and learn
  counters, the device that runs it), `GET /api/heap` and a `heap` object in
  `/api/status` (free heap, largest block, minimum since boot), and a `reset`
  object in `/api/status` (the last Z80 reset's flush and soft-reset times,
  the slowest device).
- `size` accepts `K` / `M` suffixes in `[ramdisk]` and `[pico_rd]`.
- `tests/cow_ramdisk`: host tests (ASan/UBSan) for the cow store, the image
  resolution over an emulated flash_fs, learning, power cuts and pico_rd
  addressing.

### Changed

- **flash_fs**: deleted files release their pages (TRIM; before, they stayed
  occupied); a new page is programmed before the map points at it; a map sync
  replaces erase-with-copy when a whole sector would be freed; erase and
  write counters.
- **RAM**: the memory-snoop rings live on the heap (the 5 KB alignment gap in
  .bss is reclaimed), the cloud listing buffer is allocated only while
  listing: about 21 KB more free heap.
- `[ramdisk]` (MZ-1R18): the data counter wraps inside its 64 KB page, as on
  the real card, in every mode (before, it ran on into the next page).
- `[pico_rd]`: one 24-bit position register for every backend. A position at
  or past `size` wraps at the next data access; ADDRI wraps modulo `size`;
  with `image` set and `size` omitted, the file's length is the bound; an
  empty image without `size` skips the device.
- A cow disk does no flash work at an MZ-800 reset (its persist waits for
  the next RAM-disk access); file-backed devices still flush there.

### Fixed

- `[pico_rd]` address ports: base+2 (byte 2) ORed into the page and base+3
  (byte 1) cleared the page; each now replaces exactly its own byte.
- A two-core deadlock on the double-reset path when core 1 was starting a
  flash operation (the Z80 froze until the 8 s watchdog).
- The build with GCC 14 (GitHub's `ubuntu-latest` runner): RAM_FUNC on
  template members caused a section type conflict.

### Notes

- With the default pool on a Pico W build, about 40 KB of heap is left: a
  cloud file load (49 KB) does not fit while a cow disk is active.
- With `learn` omitted, an image that carries a valid learn trailer keeps
  the trailer's mode (learning, ok or frozen); an image without one, e.g.
  copied onto the card from elsewhere, runs with `learn` off unless
  `learn=true` is set. Let the card create the image instead.
- On 2 MB boards the `flash:` volume holds about 1 MB, so 512 KB images;
  16 MB boards also take 1 MB and 4 MB images (raise `learn_cap` for the
  first learning of a 4 MB image).

## v0.4.0 — 2026-09-15

The management protocol between the MZ-800 and MZPico is now the Unicard
"MZFREPO" protocol; the boot menu and the file explorer were rewritten on
top of it and gained a set of features. No ini changes are needed for an
existing configuration (the `[pico_mgr]` section keeps its name).

### Added

- **Unicard-compatible repository**: the `pico_mgr` device speaks the
  documented Unicard protocol on ports 0x50/0x51 (streamed parameters, 4-byte
  status record, READDIR/FILELIST, OPEN/SEEK/TELL/SIZE with getc/putc data
  streaming, STAT/UNLINK/RENAME/MKDIR, GETFREE, CHDIR/GETCWD, RTC, FDDMOUNT
  into floppy drives 1-4 and the Quick Disk). MZIX (uMZix) detects it as a
  repository; UNIBOOT and the Unicard manager can load through it.
  MZPico extensions at 0x90-0x9F: LISTVOL, GETCONFIG, WIFISTATUS, INFO,
  SETSORT (launchable filter), SERVEDSUM (transfer verification), MOUNTS,
  SETCONFIG (edits the loaded `mzpico.ini` in place), COPY (device-side copy,
  cloud downloads included).
- **Explorer**: F1 file info (MZF header: Sharp name, attribute, load/exec,
  body size; DSK geometry), F3 mount manager (what is in drives 1-4 and the
  Quick Disk; mount a DSK, a directory or an MZQ into any of them, boot with
  B), F4 recent launches (last 8, launched with 1-8), resume of the last
  location and selection after a reset (`mzpico.sav` on `sd:/`, `flash:/`
  as the fallback), SHIFT+F1 delete, SHIFT+F2 rename, SHIFT+F3 new folder,
  SHIFT+F4 show all files, SHIFT+F5 add the selected file to the boot menu
  (writes the `[menu]` entry into the loaded ini), a cloud activity spinner
  with ESC to stop waiting, and `S` in the info panel to save a cloud file
  to the card. Overlays close with ESC; error messages clear on the next key.
- **Menu**: F/Q/C boots that fail in the ROM (no disk, wrong disk, tape
  BREAK) now return to the MZPico menu with the ROM's message on the title
  line instead of ending in the ROM's own IPL menu. Floppy and tape on every
  known ROM (9Z-504M, JSS, Willy's), Quick Disk on 9Z-504M (the others have
  no QD driver; the Q entry is hidden there).
- `tests/unicard_sim`: host-side protocol harness for the device (108
  checks), `trace_check.py` for the optional `UNICARD_TRACE` port log.

### Changed

- The menu and explorer talk to the firmware through the Unicard protocol.
  Programs stream from an open file (no size cap, no 48 KB transfer buffer);
  listings stream one record at a time and are sorted on the Z80 (Shell sort;
  cloud listings keep the server's order); listing cap 600 entries.
- Keyboard handling in the menu and explorer follows Sharp BASIC's GETL
  routine: matrix scan with debounce, first repeat after ~0.55 s then ~20/s,
  no more false double presses.
- Both programs switch the machine to MZ-700 mode at start: with the mode
  switch in the 800 position the ROM hands them over in MZ-800 mode, which
  showed as a black screen and a dead keyboard (Frugal-Board issue #1).
  Launched programs still get the mode the switch selects.
- The boot menu's title is "Make ready MZPico", at the ROM's position.
- Default `base_port` of `[pico_mgr]` is 0x50 (was 0x40).
- FDC: `ejectDrive()` (used by FDDMOUNT with an empty path). QD: a remount
  of the image already in the drive works (the previous image is released
  first); a failed QD mount is reported instead of silently leaving the
  drive empty.

### Removed

- The old `pico_mgr` protocol on ports 0x40/0x41/0x44 and its 49 KB transfer
  buffer; the Pico W builds gain that RAM back for devices. Third-party
  software written against the old protocol must move to the Unicard
  commands. A `[unicard]` section left over from the v0.4.0 release
  candidates is ignored; `[pico_mgr]` is what the menu needs.

## v0.3.2 — 2026-09-07

Bug-fix release for the v0.3.1 Deluxe bus change. No configuration changes,
no other changes.

### Fixed

- Deluxe: v0.3.1 turned the data transceiver toward the Z80 on core 1's
  go-word sent *before* the port handler ran, with the Pico's data pins still
  inputs, and its read state machine watched /RD mid-cycle to learn whether
  the Z80 had given up. On one board layout the early flip drove a floating
  byte and corrupted roughly one read in ten thousand (BASIC and larger
  programs loaded with wrong bytes, the explorer showed garbage, a soft
  reset could end in "SRAM checksum error"); on the other layout a glitch
  coupled into the /RD input abandoned reads core 1 was serving (BASIC froze
  after loading in about a third of attempts). v0.3.0 was unaffected. The
  read state machine now waits for one verdict word per read from core 1:
  1 = serve, sent only after the byte is on the pins and immediately before
  /WAIT is released, or 0 = nobody listens. Unserved ports are still never
  driven (the v0.3.1 two-card and SRAM-probe fix stands), a served port
  never has a stale or floating byte driven onto the bus, and no bus input
  is sampled mid-cycle any more. Bisected v0.3.0 → v0.3.1 on hardware and
  verified with a checksummed 42 KB load and rdrtest.

## v0.3.1 — 2026-09-06

Bug-fix release: two regressions/defects found booting MZIX (uMZix) and running
two MZPico cards on one expansion bus. No configuration changes.

### Fixed

- Deluxe: the data transceiver is now turned toward the Z80 only for reads
  a device actually serves. Previously every I/O read re-drove the stale
  Pico-side bus level onto the Z80 data bus, so the ROM's SRAM-card probe
  read its own 0xA5 back ("SRAM checksum error" on any ini without
  `[sramdisk]`) and a second MZPico card on the same expansion bus had its
  replies overdriven (a Frugal floppy card beside a Deluxe was invisible).
- FDC: READ SECTOR no longer refills its data buffer past the end of the sector.
  On the physically last sector of an image that refill hit end-of-file and
  the command terminated with a CRC error, so any program whose data ends on
  the last sector of the disk failed to load — MZIX (uMZix) stopped booting
  in v0.3.0 with a blinking border (its loader's read-retry loop). Regression
  from v0.3.0's read-error reporting; v0.2.0 masked it by leaving the
  controller BUSY, which the loader cleared with FORCE INTERRUPT.

## v0.3.0 — 2026-08-16

### Highlights

- **Directory-mounted floppy disks** — point a drive at a plain directory and
  it is served as a live floppy: MZF files appear as a Disk BASIC disk, or
  any files as a LEC CP/M data disk. Fully writable: guest saves, deletes and
  renames become real files; formatting the disk clears the directory.
- **Complete MZ-800 sound** (Deluxe board) — the 8253 beeper joins the
  existing SN76489 PSG emulation, covering monitor beeps, S-BASIC `MUSIC`,
  MZ-700 melody, and 1-bit "beeper engine" game music with microsecond
  event timing; both chips mix into the I2S output.
- **Paged RAM disk (MZ-1R18 style)** — a new `ramdisk` device (Deluxe
  board) with 64 KB page switching and full 16-bit addressing, backed by
  Pico RAM or by an image file for persistent content.

### Added

- Directory-mounted floppy (`image_disk<N>=` a directory; `fs_disk<N>=basic|cpm`
  or auto-detect). Honest free-space reporting and write-error propagation to
  the guest; not bootable by design.
- `ctc` device: the 8253 beeper, fed from both the I/O-mapped ports and the
  memory-mapped E00x path (captured with a hardware memory-write snoop and
  ~1 µs timestamps), with mode-aware GATE0 and bank-switch tracking. The
  I2S path was reworked into a multi-source mixer so it plays alongside
  the existing `psg` (SN76489) device, with matched volume defaults.
- `ramdisk` device: MZ-1R18-style paged RAM disk with full 16-bit
  addressing, RAM- or file-backed (Deluxe board only — Frugal cannot
  capture the 16-bit positioning; use `pico_rd` there).
- FDC: track formatting (WRITE TRACK), READ TRACK, multi-sector transfers,
  per-drive write protection (`write_protected<N>`); formatting an empty
  image file creates a usable disk.
- Writable directory-mounted Quick Disks: saving from the MZ-800 creates real
  `.mzf` files; QD formatting clears the directory.
- Soft Z80 reset: the reset button re-initializes devices in place — WiFi
  association and audio survive, explorer-mounted images revert to the ini
  configuration. Press twice within a few seconds for a full restart.
- Minimal HTTP status API on Pico W builds (port 8080): `/api/ping` and
  `/api/status` liveness/uptime checks; groundwork for future remote
  control.
- 16-bit I/O addressing on Deluxe for reads and writes (high address byte
  available to devices).
- `sd:/mzpico.ini` is used when present; internal flash is the fallback.
- Board-aware configuration: one ini works on every board — sections for
  devices the board cannot support (e.g. sound on Frugal) are skipped.
- Out-of-RAM resilience: a device whose buffers do not fit is skipped with
  the rest of the system booting normally, instead of halting.
- Commented default `mzpico.ini` written on flash format: every device
  section present, common options shown, `pico_rd` file-backed.

### Fixed

- Power-up boot race: single-pass cold boot (the historic double-reboot
  workaround burned ~100 ms of a ~180 ms budget); 16 MB builds additionally
  run QSPI flash at a clone-safe 45 MHz.
- Flash filesystem hardening: double-buffered metadata (a power cut during a
  write can no longer lose the volume), freed pages quarantined until
  metadata is persisted (fixes a total-loss scenario after over-filling the
  volume), no auto-format of damaged volumes, full-disk overflow guard,
  and much faster device-side formatting.
- Cloud commands run asynchronously on core 0: no more multi-second bus
  holds or frozen audio during cloud transfers; WiFi reconnect backoff no
  longer blocks audio.
- Frugal boards: write data is captured in the PIO at /WR time, closing a
  sampling race under load.
- Quick Disk: save trailer format, end-of-media reads, write-protect
  reporting.
- FDC: write durability (per-sector sync), disk-swap teardown, empty-drive
  crashes.
### Changed

- Build hardened against z88dk toolchain drift (the snap auto-updates; a
  z88dk behavior change once broke the explorer's execute key in fresh
  source builds — release binaries were unaffected).

- Default `mzpico.ini` now includes the sound devices and ships `pico_rd`
  file-backed (`image=flash:/pico_rd.img`) so the default set fits Pico W
  RAM.
- README substantially expanded: board-support matrix, complete
  all-devices/all-options example configuration, per-device references for
  `pico_rd`/`pico_mgr`, RAM budget guidance, directory-mount documentation.

### Migration notes

- **Beeper**: existing `mzpico.ini` files predate the `[ctc]` section — add
  `[ctc]` (Deluxe) to get beeper sound. The new default ini includes it, but
  the default is only written when the flash is formatted.
- **Flash volumes**: volumes created by v0.2.0 or older keep working but
  lack the new power-loss protection. Back up the files and reformat with
  the `mzpico_format` UF2 to upgrade.
- **Pico W RAM**: if you use `pico_rd` on a W build, prefer a file-backed
  image (`image=...`) — a RAM-backed 64 KB pico_rd plus the full default
  device set exceeds the W heap.

## v0.2.0 and earlier

See the [GitHub releases page](https://github.com/MZPico/MZPico-firmware/releases).
