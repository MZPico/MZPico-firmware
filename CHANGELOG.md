# Changelog

All notable changes to the MZPico firmware.

## Unreleased

### Added

- **"Settings" is now called "Setup"**, in the boot menu (still on `S`), in
  the program and in the documentation: v0.7.0's Settings and this Setup are
  the same program.
- **Setup saves on request, like the setup of a PC**
  ([#57](https://github.com/MZPico/MZPico-firmware/issues/57)). Changes stay
  in the card's memory; `mzpico.ini` is written in one go when you save, on
  the new page **Exit**: *Save and exit*, *Save and restart*, *Save*,
  *Discard changes*, *Exit, do not save* - or, with nothing changed, *Exit to
  the boot menu* and *Restart the card*. It is the only way out: `ESC` in the
  page list goes to that page and no further. A `*` in the title and before
  the name of each page that holds a change shows what is not saved yet;
  setting the value back takes the star away. Saving checks the
  configuration first and asks "Save anyway?" when it finds problems. Sound
  levels, drives, the time zone and WiFi still act at once; dropping the
  changes takes them back, and so do **RESET and power-off**. A save that
  fails (a full `flash:/`) loses nothing: the changes stay and can be saved
  again. The explorer's "add to boot menu" writes at once as
  before. Protocol: `FORM` ops SAVE and DISCARD
  ([docs/unicard.md](docs/unicard.md#the-draft)).
- **The Config page works like the other pages**
  ([#59](https://github.com/MZPico/MZPico-firmware/issues/59)). *Settings
  stored on* `sd:/` or `flash:/` moves the file with the next save; *Load
  previous settings* and *Load default settings* put a whole set of settings
  into Setup, with a star on every page that differs, and nothing is written
  or used before you save and restart. The default settings keep the WiFi
  network. Every save keeps the file from before as `mzpico.bak`; loading and
  saving it goes back and forth. The page's old copy, swap and "write the
  defaults" actions are gone, and with them the command `INIDEFAULT` 0x94.
- **The Options page is now the last row of Devices**, *All settings
  (expert)...*: the same editor for every section and key of `mzpico.ini`.
- **Setup grows from an ini editor into pages for everything the card
  does.** The page list is Card, WiFi (Pico W), Sound (Deluxe), Drives,
  RAMdisk, Clock, Menu, Config, Devices, Exit: the everyday pages above
  Config, the expert one below. The pages are composed by the card (see
  "Setup runs on forms" below); the setup program on the Z80 has room for
  12 of them.
- **Setup: Drives page** (issue #28). Floppy drives 1-4 and the Quick
  Disk, one row each with what is in the drive ("Floppy 2   games/  prot",
  "empty"). `CR` opens a drive: **Disk** (the file picker: a DSK/MZQ image
  or a folder; `DEL` empties the drive), **Folder format** (auto / BASIC /
  CP/M, floppy drives) and **Write protect**. Unlike on the other pages a
  change is **made at once** in the running device, like the explorer's F3
  mounts; once saved the disk is still there after a reset and after a
  restart. Refused with a message: an image or folder
  that another drive already holds ("Already in Floppy 2"). A folder that
  does not fit the RAM is reported ("Set, no RAM to mount it").
  A controller that is off or not in the ini is one row leading to its
  switch on the Devices page; a second controller's drives are listed as
  "fdc2 #1". The page is composed by the card (`src/setup_page_drives.cpp`,
  the running devices behind `src/mz_devices/setup_drives_live.cpp`): the
  Z80 setup program did not change. Host tests: the page through
  `unicard.cpp` (sim.cpp 12k) and against the real `fdc.cpp`/`qd.cpp`
  (`tests/unicard_sim/drives_real.cpp`). On a
  drive's *Disk* row the footer says `DEL empty`; an empty drive whose ini
  names a disk says `Not mounted. ini: <name>` instead of `Until reset`.
- **Setup: RAM disks page** (issue #30, `RAMdisk` in the page list,
  before Clock). The MZPico RAM disk (`[pico_rd]`) and the paged RAM disk
  (`[ramdisk]`, Deluxe; "(Deluxe)" and locked on Frugal) in plain words:
  on/off (a disk that is not in the file is added - the PicoRD as a 64K
  file on `flash:/`, the paged disk in RAM, or in a file when RAM is
  short; the Devices page's port check applies), **Size** (64K, 128K,
  256K, 512K, 1M; a disk in RAM 64K and 128K; sizes that cannot fit are
  skipped), **Storage** (RAM / a file / image+RAM = `mode=cow`; switching
  fills in the image `flash:/pico_rd.img` or `flash:/ramdisk.img` and a
  size, removes `mode` and `image` again on the way back), **Image** (the
  file picker; an image that exists brings its size), **Read only**, and
  **Advanced...** for the cow pool and learning. **Fits?** says whether
  the card can hold the configuration at the next start - RAM ("RAM:
  needs 74K, has 168K": the free heap now plus what the RAM disks hold)
  and the image's volume ("flash:/ needs 448K, has 1.0M"). What surely
  does not fit is refused with the numbers; within 8 KB of RAM or 16 KB of
  disk space it is accepted with "Set, but it may not fit". Changes apply
  after Exit -> Save and restart. No change on the Z80: the page is a
  form of the card (`src/setup_page_ramdisks.cpp`); a SET can now write
  several keys (`form::Plan::more`). Devices ->
  *Switched on* for a RAM disk that is not in the ini creates it the same
  way (file on `flash:/`, fit check).
- **Setup: Menu page** (issue #29). The boot menu's own entries without
  typing ini keys: one row per `[menu]` entry in the menu's order ("1 Flappy
  flappy.mzf"), **Add an entry...** (pick a program, a disk image or a
  built-in program in the file picker; the entry gets a free key and the
  file's name, and its page opens), `CR` on an entry changes its **Key**,
  **Name** or what it **Starts**, `DEL` removes it after `Y`. The built-in
  keys F, Q, C, M and S and a key another entry uses are refused, the page
  shows the limits (13 entries, 24 characters of name) and says what is
  wrong with hand-written entries the menu cannot use. **The boot menu
  shows a change as soon as it is saved**, no restart. **At power-on**
  sets `[sramdisk] image`: the boot menu, the explorer or a program (after
  a restart; a program there means no menu and no Setup, and the page
  says so). Going back to the menu or the explorer also takes out an
  `allow_boot=false` that would hide it from the ROM, and is refused when
  `in_ram=true` asks for a copy that does not fit.
- **Setup: the order of the boot menu** (issue #44). An entry's page has
  **Move up** and **Move down**: `CR` moves the entry one place in the menu,
  the page says where it is now ("Now 2nd of 5", also in its title) and the
  cursor stays on the row, so pressing `CR` again moves it further; at the
  first or last place the row says so. A **changed key keeps the entry's
  place** (it used to go to the end). In `mzpico.ini` only the `key_` lines
  trade places or get their new name: comments, blank lines, the lines' own
  quoting and trailing comments and the line ends are kept byte for byte
  (`src/ini_move.cpp`, written through a temporary file like every other
  change). The boot menu shows the new order once it is saved. With hand-written
  files a move can change what the menu shows - more than 13 entries, two
  entries on one key - and the page then says it ("Now 13th: S is not
  shown"). No change to the Z80 programs.
- **Setup: Devices page** (issue #31). Every device with its state and
  first I/O port - one row per device section of `mzpico.ini` ("Floppy
  drives  on  0xD8"; `[fdc2]` is "Floppy drives 2"), and the device types
  the file does not have as "off". `CR` opens a device: **Switched on**
  (`enabled`; switching on a type that is not in the file adds its
  section), **Base port** (typed; `DEL` = the default) and **All its
  settings...**, every key of the section. `[pico_mgr]` and `[sramdisk]`
  stay on ("Needed for the menu"), the SRAM card stays at 0xF8 (the ROM
  boots it only there), the beeper's ports are fixed, and a device this
  board cannot run shows "(Deluxe)". Changes apply after Exit -> Save and
  restart.
- **Setup: the SRAM card's rows** (issue #43). Devices -> SRAM card
  (boot) now has **Boots at start** (`allow_boot`), **Read only**
  (`read_only`), **Copy into RAM** (`in_ram`) and **Size** between "Base
  port" and "All its settings...". The rows show what the firmware does
  with the keys: "Boots at start" cannot be switched off while the image
  is `@menu` or `@explorer` ("Without it: no menu, no EB") - the ROM asks
  the card before every use, the monitor's `EB` included, so nothing would
  start the menu or Setup again and the way back would be `mzpico.ini`
  on a PC; an ini that has `allow_boot=false` shows it and `CR`/`DEL`
  switch it back on; All settings still writes the key; "Copy into RAM" shows its cost ("RAM: needs
  12K, has 149K") and runs the RAM disks page's fit check - a sure "no" is
  refused with the numbers, a close one accepted with "Set, but it may not
  fit", and the RAM disks page counts the copy as taken; "Read only" is locked until the copy is on (served from flash the
  card is read only anyway), both are locked for an image file; "Size"
  shows the image's length and takes no value, because `size` is not used
  while the card has an image. `DEL` puts a row's default back and takes
  out a key that has no effect. No change on the Z80
  (`src/setup_page_sram.cpp`). New host test `tests/sram_probe`: the ROM's
  SRAM probe, load and save against the real `sramdisk.cpp`.
- **Port check.** Switching a device on or moving it is refused when one of
  its ports belongs to another switched-on device ("Port 50 is used by
  pico_mgr"): of two devices on a port only the first answers reads and
  both get the writes, and a third is silently not connected. The shared
  reset strobe of the SRAM card and the paged RAM disk (read of 0xF8) is
  allowed. A device that is off can be moved anywhere ("Set, but fdc
  uses D8"). All settings takes such a change and reports it with the
  same sentence instead of "Set: save+restart on Exit". The ports of a
  device type come from a table (`src/dev_ports.cpp`, tied to the device
  headers by static_asserts), so nothing is instantiated to ask.
- **Setup: a file picker** (issue #27). `CR` on a path key
  (`image_disk1`..., `image`) opens a browser of `sd:/` and `flash:/`
  instead of a text field: Up/Down, Left/Right for 14 entries at a time,
  `CR` opens a folder or takes the file, `F1` takes the folder under the
  cursor (floppy drives and the Quick Disk accept a directory), `F2` types a
  path (a file that does not exist yet), `DEL` = none, a letter jumps to the
  first name beginning with it. It starts at the current value and lists
  only what the key can use (DSK, MZQ, MZF and `@menu`/`@explorer`, any
  file), sorted, folders first. The card sorts and filters (`FORM` op 4,
  `src/setup_picker.hpp`): one pass over the directory per window of 14
  entries, nothing kept on the heap, so the Z80 holds 14 entries however
  big the directory is.
- **Setup: WiFi -> `A`, advanced** (Pico W): the NET games relay,
  `[cloud] net_relay` and `net_port`, as two rows. The WiFi
  page's footer now reads `Up/Dn  CR network  A advanced  ESC`.
- **The WiFi password is no longer stored in plain text** (issue #42,
  Pico W). Setup saves it as `[cloud] wifi_password_enc=v1:...`,
  scrambled with a key made from the Pico's unique ID, and shows it as
  `********`; the stored password is never sent to the MZ-800 (Setup,
  `INI` 0x9F, `GETCONFIG`).
  - **Nothing to do for existing setups.** A plain `wifi_password=` keeps
    working, also in a hand-written ini, and wins when both keys are
    present. It is replaced by the scrambled line when Setup is opened,
    when the WiFi page saves a network and when a password is typed on the
    `wifi_password` row of All settings (there is one password row; `DEL`
    removes the stored password). Boards without WiFi mask a password
    found in the ini the same way (their row only removes it:
    "WiFi needs a Pico W"), and convert nothing. Never at boot: the boot path writes
    nothing and only copies the value - core 0 decodes it before its first
    join.
  - **What it protects:** a shared or leaked `mzpico.ini`, SD card or
    Setup screenshot. **What it does not:** someone holding the card
    (the firmware is open, the ID is readable), or an ini together with the
    "Pico ID" of the Card page.
  - **SD card moved to another MZPico:** that card cannot read the value;
    it does not try to connect, and its WiFi page says "State: password
    needed / Stored password unreadable" - pick the network and enter the
    password again. `WIFISTATUS` 0x93 gained a flags byte after the SSID
    for this (bit 0).
  - **Downgrade note:** firmware v0.7.0 and older ignores
    `wifi_password_enc`, so after a downgrade WiFi does not connect until
    the password is entered again (or `wifi_password=` is put back).
  - How: ChaCha20 with a keyed BLAKE2s check value, keys = BLAKE2s of a
    firmware constant and the board ID, random nonce per save, fixed
    126-character value whatever the password's length
    (`src/wifi_secret.hpp`; no library - mbedTLS is not linked). Costs
    about 3.7 KB of flash and 0.9 KB of RAM on Pico W builds; other builds
    carry the masking and the setup program's 218 bytes for the WiFi
    page's message (about 1 KB together).
    Host tests: `tests/wifi_secret/run.sh` (RFC vectors, values checked
    against Python hashlib + openssl), `tests/unicard_sim/wifi.cpp`.
- **Setup: the configuration is checked before the card restarts**
  ([#32](https://github.com/MZPico/MZPico-firmware/issues/32)).
  Saving and restarting (*Exit*) list the problems of the `mzpico.ini` the
  card is about to load: with an error ("the menu may not come back") the
  answer defaults to No, with warnings only to Yes; without problems it
  restarts as before. *Config → Check for problems* shows the same list at
  any time; `CR` on a problem opens the settings of its section and checks
  again afterwards. The check, the Devices page and boot use one port table,
  one list parser and one rule for two devices on a port
  (`src/dev_ports.cpp`), and its word on whether the RAM disks and the SRAM
  card's RAM copy fit is the one of their pages (measured, not estimated).
- **Configuration check command** (Unicard extension `0xB3` INICHECK):
  the card test-parses the `mzpico.ini` the next start will load and lists
  what is wrong with it, without creating a device or disturbing a running
  one. Errors: a line that makes the whole file unreadable, port lists of
  the wrong length (both stop the card from starting), no `[pico_mgr]` (no
  menu). Warnings: an `[sramdisk]` with an empty `image=`, unknown section types
  and keys, devices the board cannot run, more than two devices on a port
  or two devices sharing one, port numbers and values that are not what
  they look like, images that are not there, `mode=cow` disks that cannot
  start, and devices whose buffers will not (or may not) fit in RAM. The
  record format is in [docs/unicard.md](docs/unicard.md#inicheck-0xb3).
- **Stack high-water marks.** Both core stacks are painted at start
  (tens of microseconds) and the deepest use is reported - core 0's
  since start, core 1's since the bus is served (boot's own depth
  separately) - with an overflow flag: on Pico W in `GET /api/heap` (`"stack"`), on every board
  in `CARDINFO` bytes 62/63 - `tests/make_stktest_mzf.py` builds
  `stktest.mzf`, which prints them on the MZ-800 (four hex digits: core 1,
  core 0, in units of 16 bytes; `FF` = overflow). Details, the per-path
  budget and the rules for new code: `docs/design/core-stacks.md`;
  `scripts/stack_depth/` is the tool the budget comes from.

### Changed

- **Setup runs on forms** (issue #26; no visible change). The setup
  program was nearly full on the Z80 (2.4 KB left below the stack), so the
  pages of settings are now composed by the card and the Z80 keeps one
  generic renderer/editor: the Card page, the Sound sliders and the whole
  every-key editor (sections, keys, adding and removing) are rows served by
  the new unicard command `FORM` 0xB2 (`src/setup_form.hpp`: the page list
  of this board, the rows of a page as shown, everything about the row under
  the cursor, and "change this row" - the card checks the value, changes
  it through the SETCONFIG path and answers with the message to
  show). A new page of settings now costs flash on the Pico and nothing on
  the Z80: setup's end of memory went from 0xC650 to 0x9966 with
  all the new pages (14 KB free below the stack).
  WiFi, Clock and the Sound page's live preview and test tone stay
  hand-written. `INI` 0x9F is unchanged (the Clock page still reads
  `[clock]` with it). One difference in a
  corner: a section with more keys than the list holds (28) shows the next
  hidden key after one is deleted, because the list is read from the file
  again after every change.

- **The explorer says what lasts and what does not.** The `F1` panel is about
  the file only (firmware version and IP address are in Setup), the `F3`
  mount manager says "Mounted here: until RESET" and where to keep a disk
  (Setup, Drives), and "add to boot menu" where the entry is edited.
- **A power-off while `mzpico.ini` is saved** leaves a complete file in every
  case: the old one is renamed, not deleted, before the new one takes its
  name.

### Fixed

- **Boot menu, `C` (cassette):** the screen was not cleared, so the prompt was
  written into the menu ("Make ready CMTico") and the menu stayed on screen
  while the card waited for the tape. Loading itself worked. Since v0.4.0.
- **Changing a setting was refused ("Access denied") in a section with many
  blank lines** of an ini with LF line ends, and an ini could grow past the
  16 KB the card reads back. Both are older than this version.
- **A reset during a save into a folder** mounted by the explorer or by Setup
  over the configured disk drops the unfinished directory now, as it does for
  the configured folder, instead of writing it out.
- **A full `flash:/` could not be told from a broken card.** Saving a
  setting writes a second copy of `mzpico.ini` first; without room for it
  Setup said "Disk error", and the Sound page did not let go. It now says
  "flash:/ is full" (or "sd:/ is full"), and the changes stay in memory to
  be saved again.
- **A RAM disk image that does not fit no longer fills the volume.** At the
  card's start such an image was written until the volume was full, and
  stayed: 0 KB free, nothing could be saved any more. The room is now checked
  first, with 16 KB of `flash:/` kept free, and the device is skipped if it
  is short. The RAM disks page keeps the same reserve, and counts a second
  image that is still to be created. Host test: `tests/flash_full`.
- **Stack depth of the storage paths** (#46). The two core stacks are
  4 KB each (the RP2040's two scratch RAM banks - not 2 KB, as the notes
  said), and by call-graph arithmetic v0.7.0 used all of core 1's on the
  deepest paths: mounting a folder as a floppy while the previous folder
  still had changes to write (4136 bytes), a floppy read or a Z80 reset
  that triggers such a write (4216 / 4064), a Quick Disk folder mount
  (3728). Past the stack's low end lies the top of the heap, without any
  fault: harmless while that memory is free, memory corruption on a nearly
  full heap (Pico W, a large RAM disk). The same paths now take 2040-2384
  bytes; the deepest path after boot, a Setup change of a mounted
  folder, is 2652 (was 4272). The large locals
  on them - `FILINFO`, `FIL`, `DIR`, a 512-byte sector copy under every
  flash:/ write, `device_main1`'s own 616 bytes under every handler - are
  now statics, object members or short-lived frames of their own.
  +0.4 KB of RAM and 376 bytes per mounted floppy folder, no change in
  behaviour.
- **Boot**: reading `mzpico.ini` needs ~8.2 KB of stack (the ini parser
  keeps five 1 KB line buffers), twice what a core has; every boot ran
  ~4.7 KB into the top of the heap region, which is unused at that moment.
  It now runs there on purpose, on a stack borrowed from the top of the
  heap region, and leaves the core stack alone; until the parse is done
  the heap ends below that stack, so even a very large ini cannot run into
  it. An ini that does not fit into memory now counts as unreadable (the
  one in flash is used) instead of being cut off without a word.
- **`[sramdisk]` with an empty `image=`** (#35) left the SRAM card without
  anything behind its ports: the ROM's first look at it stopped the card.
  An empty `image=` is now the default, `@menu`, like a missing key; the
  port handlers survive a card without a source, and an image file that is
  not there reads as 0xFF. The configuration check says "image= is empty /
  @menu is used" (a warning now, code 5), and the SRAM card's page treats
  it as the boot menu.
- **`EB` after `ES` on the read-only SRAM card** (#49), the default one: a
  refused save left its first byte readable until the next reset, so the
  monitor's `EB` ended in a checksum error. The card now gives a written
  byte back only to the ROM's own test (one byte, read back once).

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
