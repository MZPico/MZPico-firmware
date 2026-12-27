# Settings forms

How the Settings program (`@setup`, `external/manager/setup.c`) gets its
pages since issue #26. The user-facing description is
[../settings.md](../settings.md); the record layouts are in
`src/setup_form.hpp`. The program is called **Setup** for the user since
v0.8.0; this note, the code and the file names keep "Settings". What it calls
the Options page or editor is Devices -> "All settings (expert)..." now.

## Why

Up to v0.7.0 every page was hand-written Z80 code and data. With six pages
the program ended at 0xC650 — 2.4 KB below the stack at 0xD000 — and one
more page like Sound (2–3 KB) did not fit. The Pico has room (tens of KB of
flash), the Z80 does not. So the firmware composes the pages and the Z80
keeps one generic renderer/editor.

| setup, from the map | v0.7.0 | with forms |
|---|---|---|
| compiled code | 32,467 B | 19,557 B |
| constant data (texts) | 3,930 B | 2,958 B |
| variables (BSS) | 8,113 B | 2,122 B |
| end of the program (`__tail`) | 0xC650 | 0x7719 (0x9966 with every page of v0.8.0) |
| free below the stack | 2,480 B | 22,759 B |

(The Devices page and the WiFi page's advanced form, issue #31, added 202
bytes: link rows and `form_open`. `__tail` 0x77E3.)

Where it came from: the Options editor (8.5 KB of code, 6.6 KB of tables:
28 keys × 176 B, 24 sections, 12 types), the Sound page's loading and
number parsing (1.7 KB + 0.7 KB), the Card page's formatting (2.4 KB), and
2.5 KB of `mz-comm.c` clients that setup never calls (sccz80 links whole
files; `-DMZ_SETUP` leaves them out).

## The command

`FORM` 0xB2, parameters `op n page section key value` (two bytes and four
strings; the unused ones are sent empty).

| op | Does | Answer |
|---|---|---|
| 0 PAGES | The page list of this board | one 10-byte record per STSR poll: kind, label[9] |
| 1 ROWS | The rows of `page` | 33-byte records: a header (version, page flags, row count, title), then one per row: widget, flags, y, num, text[29] |
| 2 FIELD | Everything about row `n` of `page` | 194 bytes: widget, flags, num, aux[3], section[32], key[32], edit[64], line1[29], line2[29] |
| 3 SET | Changes the row `key` of `section`; `n` = what to do (0 write `value` - an empty `value` removes the key, and key `*` with an empty `value` removes the whole section, as SETCONFIG does; 1 next/toggle; 2 back to the default; 3 "may this new key be added?") | 63 bytes: code (0 done, 1 refused), row to select, msg[29], name[32] |
| 4 DIR | One window of the directory `page` for the file picker: `section` = what the row accepts, `n` = mode and anchor kind, `key` = the anchor name | 67-byte records: a header (version, flags, count, cursor, hint[29], msg[29]), then up to 14 entries: kind, size[6], name[60] |
| 5 SAVE | Writes the draft to `mzpico.ini` | none; status bytes 2 and 3 = the pages that hold unsaved changes |
| 6 DISCARD | Drops the draft; `n` = 1: and closes it (Settings is left) | as SAVE |

Design points:

- **The row text is composed by the card**, column layout included. The
  Z80 prints it; it knows nothing about ini keys, types, defaults or
  ranges. That is what makes a new page free on the Z80.
- **Rows are small, details come on demand.** The Z80 keeps 30 rows of 33
  bytes. Section, key, the text an editor starts with and the two help
  lines arrive with FIELD when the cursor reaches a row (one round trip per
  cursor move).
- **Nothing is cached on the card** but the unsaved changes
  ([the draft](#the-draft-issue-57)). Every call reads the loaded
  `mzpico.ini` again (it is at most 16 KB), or the draft of it. After a SET
  the Z80 loads the rows again.
- **SET decides on the card**: toggling, stepping a choice (`auto` = the key
  omitted), number and port ranges, "Needed for the menu", naming a new
  section (`fdc2`…). The write itself is the SETCONFIG path
  (`UnicardDevice::applyConfig`), so quoting and the live time-zone change
  are shared. A failed write is the usual FatFS error; a refusal is a
  normal answer with the message to show.
- **Versioned**: byte 0 of the ROWS header (1). Setup is served by the same
  firmware, so the two always match; the byte is there for other clients.
- Record sizes and widget/flag values are duplicated in `setup.c`: change
  both.

Widgets: 0 info text, 1 toggle, 2 choice, 3 number, 4 port, 5 text, 6 file
(a path: the file picker), 7 slider, 8 action, 9 link (opens the page its key names), 10 "Add
a …". Row flags: 0x01 dim (a default, not in the file), 0x02 pan slider (on a file row: DEL empties it, the footer says "DEL empty"),
0x04 set in the ini, 0x08 locked (edit[] says why), 0x10 applies at once,
0x20 advanced, 0x40 the menu needs it, 0x80 not in the catalog.

## Pages today

| Page | Rows | Used by |
|---|---|---|
| `card` | info rows built from the CARDINFO record | Card |
| `sound` | one slider per level of the psg/ctc sections this board runs (aux: AUDIOSET control, test channel, PSG port) | Sound |
| `ini` | the sections with descriptions, "Add a section..." | Devices → All settings |
| `types` | section types that can be added; SET adds one | All settings → Add a section |
| `=<section>` | the keys of a section: the catalog's (`src/ini_catalog.cpp`), then the file's own, "Add a key..." | All settings → a section, a device's "All its settings..." |
| `Devices` | one link row per device: name, on/off, base port (issue #31); the last row opens `ini` | Devices (a `K_FORM` page) |
| `dev=<section>` | one device: its switch, its base port, a link to `=<section>`; an `sramdisk` section also "Boots at start", "Read only", "Copy into RAM", "Size" (issue #43) | Devices → a device |
| `net` | `[cloud] net_relay`, `net_port` (Pico W) | WiFi → `A` |
| `Drives` | one link row per floppy drive and Quick Disk: what is in it (issue #28) | Drives (a `K_FORM` page) |
| `drv=<n><section>` | one drive (`drv=1fdc`, `drv=0qd`): the disk (a picker row), the folder format, the write protection | Drives → a drive |
| `RAMdisk` | `[pico_rd]` and `[ramdisk]`: switch, size, storage, image, read only, "Fits?" (issue #30) | RAM disks (a `K_FORM` page) |
| `rdadv=<section>` | the `mode=cow` details: pool, learning, a link to `=<section>` | RAM disks → Advanced... |
| `Menu` | one link row per `[menu]` entry, "Add an entry...", "At power-on" (issue #29, `src/setup_page_menu.cpp`) | Menu (a `K_FORM` page) |
| `menu=<ini key>` | one entry: Key, Name, Starts, Move up, Move down | Menu → an entry |

Hand-written on the Z80, on purpose: the WiFi scan and connect dialog, the
Clock page and its dialogs, the check for problems and the Exit page, the
section list of `ini` (`all_settings`: DEL removes a section; `form_open`
hands it over, so a link row is enough to get there), and on the
Sound page the slider drawing, the live preview (AUDIOSET), the test tone
and save-on-leave.

## Devices and the port check (issue #31)

The first page that is only a form: `Devices` is in the page list with kind
`K_FORM`, and the Z80 gained nothing for it but **link rows** — CR on a
`W_LINK` row of any form opens the page its key names (`form_link` in
setup.c) and comes back to the row it left. `Devices` → `dev=<section>` →
`=<section>` is three forms deep.

- **The ports of a device type** come from `src/dev_ports.cpp`, a table of
  what the classes declare (`getReadPorts`, `getWritePorts`,
  `applyBasePort`): no device is created to ask it. `dev_ports_check.cpp`
  static_asserts the bases and counts against the device headers.
  `dev_resolve_ports` follows `device_main1`: explicit `read_ports` /
  `write_ports` lists, else `base_port`, else the defaults.
- **A clash** (`clash()` in setup_form.cpp) is the changed device, taken as
  switched on, against every other device the next boot starts (section
  present, type usable on this board, not `enabled=false`): a read port
  both listen on — unless both are strobes, the sramdisk/ramdisk reset on
  0xF8 — or a write port both listen on, or a third listener on a strobe
  port (`MAX_DEVICES_PER_PORT` is 2; `listenPorts` drops the third without
  a word). Only the changed device is checked: a clash elsewhere in the file
  does not block an unrelated change.
- **Refused or said.** `dev=<section>` refuses (code 1, nothing written).
  For a device that is switched off, a new port is written with "Set, but
  … uses …"; switching it on is then refused. `=<section>` (Options) writes
  and says the same sentence: it stays the editor for everything the file
  allows.
- **Not in the file** is shown as off; switching on writes `enabled=true`,
  which creates the section at the end of the file (registration order: it
  is last on a shared port). Switching on a section that exists removes its
  `enabled` key, as on Options.
- The ini check uses the same table and the same rule, see
  [The ini check](#the-ini-check-issue-32).

The WiFi page's `A` opens the form `net` with `form_open` — the same few
lines any hand-written page needs to show a form of its own.

## Drives: a page that changes running devices (issue #28)

`src/setup_page_drives.{hpp,cpp}` — a page in a file of its own
(`form::build`, `form::plan` and the page table call into it with one line
each) and the first whose SET does more than write the ini. The Z80 program
did not change for it: link rows, a `W_FILE` row, a choice and a toggle.

- **The page works on the ini text** like every form, and asks the running
  devices through `drives::live` — two function pointers (`state`, `apply`)
  that `src/mz_devices/setup_drives_live.cpp` installs at start. Without
  them (the per-board forms test) every drive is "not running" and a change
  is the usual "Set: save+restart on Exit".
- **A row shows what is in the drive**, not what the ini says, when the
  device runs; if the two differ the help line says `Until reset. ini:
  <name>` (an explorer F3 mount) or `Not mounted. ini: <name>` (the drive is
  empty: the configured disk did not mount or was taken out) and the
  picker row's edit text is empty, so that any pick is sent (the Z80 skips a
  SET whose value equals the edit text).
- **SET**: `drives::plan` decides (the key, the "one image or folder in one
  drive" refusal against the ini's and the running drives' contents of every
  controller), `cmdForm` writes through `applyConfig` as always, then calls
  `drives::applied` with the ini as it is now. That reads the drive's whole
  configuration back from the file and hands it to the device:
  `FDCDevice::setDriveConfig` (the image `softReset()` reverts to, the
  folder format, the write protection) or `QDDevice::setConfigPath` /
  `setWriteProtected`, and — when the image changed, or the format of a
  folder that is in the drive — `setDriveContent` / `ejectDrive`, the calls
  FDDMOUNT makes, in the same context (core 1, the unicard handler, under
  EXWAIT). Write protection never remounts a floppy; the Quick Disk opens
  its image again (`setWriteProtected` always did).
- **The write comes first.** A mount that fails afterwards (no RAM for a
  folder's model, a file that does not open) leaves the setting changed and
  the drive empty, and the answer says so; the reset-revert image is the
  ini's, so a reset tries again, as a restart would.
- **Off or absent controllers** are one link row to `dev=<section>`: the
  Devices page owns the switch, no device is created from here.
- Core-1 stack: the mount runs below `cmdForm` → `applied` → `apply`, so
  the `Drive` records of `plan`/`applied` are static, and `is_dir` keeps its
  `FILINFO` static.
- `FDCDevice::setDriveContent` now clears `cur_image` when a mount fails
  (the drive is empty then; it used to keep the previous name, which
  `cmdX_MOUNTS` and this page would show).

Tests: `sim.cpp` 12k (through `unicard.cpp`, stand-in devices that mirror
the mount rules), `drives_real.cpp` (the real `fdc.cpp`, `qd.cpp` and byte
sources over the POSIX FatFS stub: mounts, formats, `softReset()` keeping
what the page set and reverting what F3 mounted), `forms.cpp` (default ini
per board class).
## RAM disks and the fit estimate (issue #30)

A page in a file of its own: `src/setup_page_ramdisks.cpp`, called
from `form::build()` / `form::plan()` (two small dispatchers, so the page is
not under the frames of the built-in pages - core 1 has 4 KB of stack and
this page calls FatFS). No Z80 change.

- **One row, several keys.** A disk is read into its section's keys, a
  change edits a copy, and the difference is written: `Plan::more` carries
  the keys after the first, `cmdForm` writes them in order (one ini rewrite
  each; a failure in between leaves the earlier ones written). "Storage"
  is a row without a key of its own: RAM = no `image`, a file = `image`,
  image+RAM = `mode=cow` and a `flash:/` image.
- **Rows have no unique key** (both disks have `size`): the page sets
  `Plan::row` itself instead of `find_page`/`find_key`.
- **What the card is asked** goes through three functions
  (`rd_ram_free`, `rd_stat`, `rd_vol_free_kb`;
  `setup_page_ramdisks_env.cpp`, FatFS and the heap), so the tests bring a
  card of their own.
- **RAM: measured, not modelled.** `rd_ram_free()` = the free heap now
  (`heap_diag_free`) + what the running RAM disks hold (`heapHeld()` of
  `RamDisk`/`PicoRD`, `CowStore::ramBytes()`) + the ini text the caller
  holds. Everything else took its share at this boot and takes it again.
  A disk needs: in RAM its size; a file ~1 KB (file object + 128-byte
  cache); cow `pool x 1030 + size/256 + size/1024 + 1 KB`
  (`CowStore::ramBytes`). Both disks that are on must fit together, so the
  verdict does not depend on the order of the sections. Within
  `RAM_MARGIN` (8 KB, as the ini check) of the limit it is "maybe"; beyond
  it "no" and the change is refused - a disk that takes the last RAM makes
  boot skip whatever allocates next, `[pico_mgr]` (the menu) included: in
  the default ini it comes after `[pico_rd]`.
- **One way to create a disk.** Devices -> "Switched on" for a `[pico_rd]`
  / `[ramdisk]` that is not in the file is handed to this page
  (`rdpage::plan_new`, called from the `form::plan` dispatcher, not from
  `plan_device` under `plan_here`'s frame): the same default storage, fit
  check and refusal; the answer's row is the Devices page's.
- **Limits of the measurement**: it is this boot's - other devices changed
  since (not restarted yet), a device that was itself skipped for RAM at
  this boot, or heap held for a moment (a cloud transfer) shift it. The
  ini check takes its verdict on these two disks from here
  (`rdpage::ram_verdicts`).
- **Disk**: the image's missing bytes against `f_getfree` of its volume
  (16 KB margin). FatFS keeps the free count after the first call; on a
  large FAT32 card without FSInfo that first call scans the FAT.
## The Menu page (issue #29)

The first page whose rows are not keys: an entry is a whole ini line
(`key_b=Basic|@basic`), so the builder and the SET rules live in a file of
their own, `src/setup_page_menu.{hpp,cpp}`, hooked into `form::build`,
`form::plan` and `form::pages` with one line each.

- **Rows.** `Menu`: a `W_LINK` row per entry (key = its page,
  `menu=key_b`; `F_SET`; edit[] = the question DEL asks), a `W_FILE` row
  "Add an entry..." (key `+`, class `A_RUN`) and a `W_FILE` row "At
  power-on" (key `power`, class `A_MZF`, section = the first sramdisk
  section). `menu=<ini key>`: `W_TEXT` Key, `W_TEXT` Name, `W_FILE` Starts,
  two `W_CHOICE` rows Move up / Move down (issue #44, below).
  The row keys are the prompts the Z80 shows, not ini keys; SET ignores the
  section the Z80 sends and takes the entry from the page name.
- **Two engine additions on the Z80** (58 bytes, `__tail` 0x8653 -> 0x868D):
  DEL on a `W_LINK` row with `F_SET` asks edit[] and sends `ACT_DEFAULT`
  (remove); after the SET of a `W_FILE` row, an answer with name[] set opens
  that page (the entry just added). Both are generic.
- **A second write.** `Plan::more` (one mechanism for every page: the
  RAM disks page uses it): further keys, written in order after the
  first. The Menu page used it for a key change until issue #44; that is a
  rename in place now (`Plan::move`, below). After a key change the page
  `menu=<old key>` is an empty page (no error): the Z80's `form_run` falls
  back to the list.
- **The menu's copy.** The firmware keeps `[menu]` parsed in RAM
  (`picoConfig`, what GETCONFIG serves to the menu program);
  `applyConfig` -> `setConfigKey` updates it with every write, in the
  file's order (a replaced key in place, a new one at the end), and
  `moveConfig` does the same for a move or a key change. So the page
  needs nothing of its own for the menu program to show it (once it is saved:
  a draft leaves the copy alone and SAVE fills it from the new text); the sim checks
  GETCONFIG after every kind of change. Keys are written lower case, as
  iniparser keeps them in RAM.
- **The rules** are menu.c's, restated in `setup_page_menu.hpp`: the key is
  `toupper(key[4])`; F Q C M are built in and win over an ini entry; `key_s`
  takes S and hides Settings, so the page refuses to create one (an existing
  one is listed with what it does and can be moved); 13 entries
  (`MAX_MENU_ITEMS` 18 = F Q C M + 13 + Settings); 24 characters of name;
  name|target at most 63 (GETCONFIG's value field).
- **The order** (issue #44): see [Moving a line](#moving-a-line-issue-44).
- Known, not touched here: `ini_edit::set` appends a new key after a comment
  block that follows the section's last key, even when that block belongs
  to the next section header (the default ini: a new `[menu]` entry lands
  under "; SRAM memory card ..."). The file still parses the same.

## The ini check (issue #32)

`INICHECK` 0xB3 (`src/ini_check.cpp`, records in [../unicard.md](../unicard.md#inicheck-0xb3))
follows boot over the text of the ini the next start will load. On the Z80
it is the Config page's: `ck_load` / `ck_show` in setup.c, the list before
the restart and under "Check for problems". It is not a form: the records are
the card's, the list with a yes/no below it is the program's.

- **One port table, one rule** (`src/dev_ports.cpp`): boot
  (`dev_parse_ports`), the Devices page and the check share the table and
  the list parser; `dev_resolve_ports` says which ports a section occupies
  (and what is odd about its values), `dev_ports_collide` /
  `dev_port_share_ok` whether two devices get in each other's way.
  Page and check differ on purpose in what they do with the answer: the
  page refuses any collision before it is saved, and a third listener even
  on a strobe port; the check describes what boot does with the file as it
  is - two devices are wired (code 14), a third is dropped (13), and a
  device boot skips (RAM, a cow disk that cannot start) leaves its ports to
  the next one. `tests/ini_check` sweeps every pair of device types and
  requires both to agree on "collides".
- **One RAM verdict.** Before the check takes the text apart,
  `ini_check_run` asks `rdpage::ram_verdicts` for what the pages say about
  the big pieces: the two disks of the RAM disks page ("Fits?") and the
  SRAM card's copy ("Copy into RAM") - same section choice, same needs,
  same measured heap (the 1.5 KB record list the command holds is given
  back to the figure), each judged beside all the others. Chosen over the
  checker's model because the figure is measured on this card - it includes
  what the WiFi stack takes at run time, which the model does not know. The
  model stays for what no page judges (folder floppies, a second
  `[pico_rd2]`) and where there is no figure (host tests). Things that fit
  only without each other are "no" on the pages for each, and each is
  listed ("not with the other RAM disk", "not with the SRAM card copy",
  "not with the RAM disks"); which one boot skips - the one that comes too
  late in the file - still decides whose ports count and whether the menu
  starts. `forms_ramdisks.cpp` and `forms_sram.cpp` compare pages and check
  over matrices of disks, copies, orders and heaps.
- **Core-1 stack**: the deepest path (the image's `f_stat` under
  `ram_verdicts`) is shallower than SETCONFIG's ini rewrite, see
  [core-stacks.md](core-stacks.md).
- **An answer other than a list restarts** as before: older firmware
  (error 1) or a failed command must not keep anyone from restarting.
## Moving a line (issue #44)

The boot menu shows the `[menu]` entries in file order, and `ini_edit::set`
can replace, drop or append a key but not move one. `src/ini_move.{hpp,cpp}`
adds the two operations that keep a line's place:

- **SWAP** `a`, `b`: the lines of two keys of a section trade places.
- **RENAME** `a` -> `b`: the line of key `a` gets the name `b` where it
  stands; its value stays (or, with a value given, is replaced - then the
  line's trailing comment goes, as with `ini_edit::set`).

What moves is a line's text without its line end: indentation, spacing
around `=`, quoting and trailing comment travel with it, the line ends
(CRLF, LF, none on a last line) stay in place, and every other byte of the
file is copied as it is - comments between entries do not move with them. A
key written twice is treated as iniparser reads it and as `ini_edit::set`
leaves it: the first line's place, the last line's text, the others go.
Section headers and key lines are recognised by `ini_edit::set`'s rules. The
file is written the same way too (`ini_edit::store`, see
[Writing the file](#writing-the-file-issue-59)), with heap buffers and the device's `fno_`; a file above
16 KB is refused; a text that would not change is not written.

`UnicardDevice::moveConfig` calls it and then makes the same change in
`picoConfig` - after the file, so a failed write leaves both as they were
(`setConfigKey` too). `Plan::move` (1 swap, 2 rename)
asks for it instead of a write: `wsec` is the section and `wkey`/`wval`
are the two keys (no new strings in `Plan`: `cmdForm` builds a `Plan`
temporary on its frame, which lies under every form write).

On the page:

- **Move up / Move down** are `W_CHOICE` rows of `menu=<ini key>`, so `CR`
  is the engine's `ACT_NEXT` and the Z80 needed no change. The answer's row
  is the row itself (the cursor stays: `CR` again moves on) and its message
  the new place ("Now 2nd of 5"); the page title carries the place
  ("Menu entry B        2nd of 5") and is drawn again with the rows. At an
  end the row is `F_LOCK | F_DIM` with the reason in edit[], and SET
  refuses with the same text.
- **Every listed entry takes part**, usable or not: the order is the
  file's, which is what the list shows, and a move is one row of that list.
  Skipping the unusable ones would make a "one place" move jump rows and
  would leave no way to choose which 13 of 15 hand-written entries the menu
  shows. A swap can change what the menu does with the two entries only in
  two ways - which side of the 13th place they are on, and which of two
  entries on one key comes first - so `plan_move` compares both before and
  after and says it in the answer ("Now 13th: S is not shown", "Now 14th:
  not shown in menu", "Now 1st: it takes key D", "Now 2nd: its key is
  taken"). Nothing becomes unusable without the page saying so, and the
  opposite move undoes it.
- **A key change** is a RENAME: the entry keeps its place, and its line its
  quoting and comment. (Before, it was "write the new key, delete the old
  one" and the entry went to the end.)
- Stack: `plan_move` has a frame of its
  own (56 bytes, no copy of the menu, no printf) that is never on the stack
  together with `load` (216). The write is `cmdForm` -> `formMove` 24 ->
  `moveConfig` 72 -> `ini_move::file` 136 -> FatFS, 56 bytes less under
  FatFS than `applyConfig` -> `setConfigKey` -> `ini_edit::set`.
- Not done: after a move, back in the list the cursor is on the row the
  entry had when it was opened, not on the entry (`form_link` restores the
  row number). Following it needs the Z80 to look the row up again.

## The SRAM card's rows (issue #43)

Four rows on `dev=<an sramdisk section>`, between "Base port" and "All its
settings...": `src/setup_page_sram.cpp`. No Z80 change.

- **Rows added to a page of setup_form.cpp, from a file of its own.**
  `form::build()` calls `srpage::build(..., build_here)`: the base builder
  runs with a sink that passes its rows on and keeps the last one (the link
  to `=<section>`); when it has returned, the four rows are sent, then the
  link. So the rows are not composed under `build_device`'s frame, and
  nothing in `build_device` changed. `form::plan()` sends the four keys
  (`srpage::is_key`) to `srpage::plan`, everything else on the page to
  `plan_here` as before. The rows have keys of their own, so
  `find_page`/`find_key` find them.
- **The rows say what `SRamDisk::readConfig` does**, which is less than the
  catalog suggests (`tests/sram_probe` replays the ROM's probe, load and
  save against the real `sramdisk.cpp` for every combination):
  - `allow_boot=false`: the card stops echoing the 0xA5 the ROM writes to
    find it (9Z-504M `E7BA`). That routine guards the boot at start
    (`E8F2`) and the monitor's `EB`/`ES` (`EAE5`): no way to the menu is
    left, hence none to Settings. So for `@menu`/`@explorer` the row
    refuses "no" ("Without it: no menu, no EB"), as "Switched on" does for
    this device; with an image file it is a plain toggle. An ini that has
    `allow_boot=false` shows it ("OFF: no menu, no EB!", "CR switches it
    back on") and `CR`/`DEL` remove the key. `=<section>` (Options) stays
    the unrestricted editor.
  - `in_ram` is looked at for `@menu`/`@explorer` only (compared exactly:
    `@Menu` is a file name to the firmware); an image file is served from
    the file, read only.
  - `read_only` counts only for the RAM copy; from flash the card is read
    only.
  - `size` is stored and compared but changes nothing once there is an
    image: the copy is the image's length, the stream wraps at 9 + its
    body. The row shows that length and takes no value.
- **A key that does nothing is locked with the reason** (`F_LOCK`, `edit[]`)
  when the file does not have it. When the file has it the row stays open
  so that `DEL` can take it out; `CR` is refused with the same reason.
- **RAM**: need = the image's length + 8 (`sr_image_bytes`); has =
  `rdpage::ram_beside_disks()`: the next boot's heap (`rd_ram_free()` plus
  the copy the running card holds, `SRamDisk::heapHeld()` through
  `sr_ram_held`) minus what the RAM disks that are on take. Verdict and
  wording are the RAM disks page's (`ram_fit`, `ram_text`, `ram_refusal`).
  The RAM disks page in turn takes the copy the ini asks for
  (`srpage::ram_copy`) off its own figure, started already or not: neither
  page saves something that pushes out what the other one saved.
- **The Menu page changes this card's image** ("At power-on"), so its other
  keys meet a new image there: `form::plan()` hands such a change to
  `srpage::guard_image`. Back to `@menu`/`@explorer`, an `allow_boot=false`
  (allowed with a program) goes first in the same change, and a RAM copy
  the ini asks for must fit; else nothing would start the menu at the next
  power-on. Options (`=<section>`) stays unrestricted; there the ini check
  warns before the restart ("the menu will not start").
- **An empty `image=`** is the default for boot (issue #35), for this page
  and for the check (code 5, "@menu is used").
- The card is asked through `sr_image_bytes` and `sr_ram_held`
  (`setup_page_sram_env.cpp`), so the tests bring their own.

## Adding a page (issues #27–#31)

1. Add it to `form::pages()` with kind `K_FORM` and its label (8
   characters; the label is also the page name) and, if it is not for every
   board, the board filter.
2. Write its builder in a file of its own (`src/setup_page_<name>.{hpp,cpp}`:
   `is_page`, `build`, `plan`) and call it from the dispatchers
   `form::build()` / `form::plan()` at the end of `setup_form.cpp` - not
   from `build_here()` / `plan_here()`, whose frames (208 / 368 bytes) the
   built-in pages need: core 1 has 4 KB of stack, and a page that calls
   FatFS or is followed by a mount must not start under them. A list page
   sets `PF_LIST` and a title; each row gets its text (`two_col`), widget,
   flags, section and key, the editor's start text and the help lines.
   `setup_form_int.hpp` has the shared helpers (`put`, `two_col`, `blank` -
   the one `Field` every page composes its rows in -, `refuse`, `bool_of`).
   Keep big records (a `Plan`, a page's model of its section) static or on
   the heap, and reset them in place: `x = X()` builds a second one on the
   stack.
3. Handle its rows in its `plan()`; several keys in one change go into
   `Plan::more` (made in order after the first; all or none in the draft).
4. Add checks to `tests/unicard_sim/sim.cpp` (section 12h).

The Z80 already shows such a page in the page list, draws it, and runs
`form_run` on CR (cursor, CR edits by widget, DEL = default). Hooks left
for the pages to come:

- **File picker (#27)**: done, see [The file picker](#the-file-picker). A
  `W_FILE` row sets `aux[0]` to what it accepts and `form_edit()` does the
  rest.
- **Applies at once vs after restart (#28)**: the message comes from the
  card ("Set: save+restart on Exit" today); a live row does its work in the
  SET handler in `unicard.cpp` after `applyConfig` (as the time zone does)
  and says what happened. `F_LIVE` marks such rows. What it changes in the
  running card must come back in `draftDrop()`, from RAM.
- **Board-dependent pages**: the page list comes from the card.
- **Advanced rows (#30)**: `F_ADV` is in the row flags; the Z80 can skip
  such rows until asked (row numbers for FIELD stay those of the full
  list). Not acted on yet.
- **Actions**: a `W_ACTION` row returns from `form_browse` with CR like any
  other; a page with actions of its own needs a few lines in setup.c.
- **Sub-pages**: a `W_LINK` row whose key is a page name; `form_run` opens
  it (see Devices above). A hand-written page opens a form with
  `form_open(name)`.

## The draft (issue #57)

Settings keeps its changes in memory until they are saved
(`src/mz_devices/unicard_draft.cpp`; the user's view:
[Saving](../settings.md#saving)).

**Life cycle.** PAGES opens the draft (after the conversion of a plain WiFi
password, which is written at once); setup sends it once, at its start.
DISCARD with `n` = 1 closes it, the last command before setup loads the menu
(`to_menu()`, the only way out but a restart); a Z80 reset closes it in `softReset()`. While it is open,
`iniText()` returns the draft and `setConfigKey` / `moveConfig` change it, so
SET, SETCONFIG and WIFISET need no cases of their own. With no draft open
nothing is different from before: the explorer's SETCONFIG writes the file.

- **The text exists only while it says something else than the file**
  (`draft_` = nullptr otherwise). After each change `draftSettle()` asks
  `form::changed_pages()`; if it finds nothing, the text is freed. So "changed
  back" is not unsaved, the line the user wrote keeps its spacing and
  comment, and a session that changes nothing costs no heap.
- **A change is made as a whole or not at all**: `draftBegin()`, the keys,
  `draftEnd(result)`. A failed allocation puts the text from before back.
  Heap: the text (default ini 1.8 KB), during a change a second one, during
  a change of several keys on top of a draft a third.
- **RAM verdicts**: `rd_ram_free()` adds the length of the text a page is
  built from, INICHECK's `held` the draft as well: neither is there at the
  next boot.
- **SAVE** is one `ini_edit::store`, to the draft's place. On an error
  file, draft and running card stay as they are. Then `picoConfig` is filled
  from the text (a draft never touches it, so GETCONFIG needs no undo), and
  the drives get the new configuration as what a reset reverts to - also for
  keys changed on Options, which a reset then brings into effect.

**Which page a change belongs to** (`src/setup_changes.cpp`): *a key belongs to
the first page in the page list on which it can be changed; Devices, whose
"All settings" has them all, comes last.* So a RAM disk's `enabled` is
RAMdisk's although Devices has the switch too, `[sramdisk] image` is Menu's
("At power-on"), and what a board has no page for (`[cloud]` without WiFi,
sound levels on a Frugal) is Devices'. A section line counts as the device's
`enabled`. RAMdisk and Menu work on the first section of a type; further ones
are Devices'.

One pass over each text gives a 64-bit sum per page. In `[menu]` and for the
section lines the order counts, elsewhere not (a key that is removed and set
again lands at the end of its section). Values are compared as the firmware
reads them (`yes` = `true`, `0xD8` = `216`), and a key that spells out its
default is the same as none: a slider moved and moved back must not leave a
star, whether the file had the key or not. Not for a disk's `size` (without
it the image's size holds) and not for keys whose default depends on another
key (`write_protected1`).

The result is a bit per place in the page list, kept as `draft_pages_` and
sent with every answer that can change it, so the Z80 asks for nothing extra
and a cursor move costs nothing: status bytes 2 and 3, and the ROWS header
(12 bits, `form::MAX_PAGES`).

**What acts at once, and how it comes back.** Every record is in RAM, because
a reset must not touch storage - core 1 has to be serving before the Z80
leaves the reset (`scripts/stack_depth` row "reset: the draft dropped": no
FatFS below it).

| | Record | DISCARD and reset |
|---|---|---|
| Sound | `levels_[]`: the level before the first AUDIOSET of each control | written back (atomics the mixer reads) |
| Time zone | the parsed rule (`clock_try_tz`) | the rule goes back; the RTC holds UTC. If date or time were set by hand under the tried zone ("Keep the time it showed?"), the shown time is kept instead |
| WiFi | network and password of the file, read and decoded at the first WIFISET (`cloud_wifi_remember`) | `cloud_wifi_revert` raises a flag, core 0 reconnects, stays put if it is on that network already, or leaves and idles when none was saved. A password the card cannot read is "unreadable" again |
| Drives | the devices' own configuration (`cfg_image`, `cfg_fs`, `cfg_wp`; `cfgPath`, `cfgWriteProtected`), which changes on SAVE only | reset: their `softReset()`, as for F3 mounts. DISCARD: `drives::discarded()` for the drives the page changed (`g_touched`: which parts), so an F3 mount in another drive survives. Both empty all drives concerned before mounting: two may have traded disks |

**On the Z80** (`setup.c`): `mark()` takes the page bits and draws the `*` in
the title and before the pages' names. `save_all()` is INICHECK, its question,
SAVE. The Exit page (`page_exit`, `act_focus`) is the only caller of
`to_menu()`; ESC in the page list only moves the cursor to it, so ESC pressed
once too often on the way out of a page does no harm. WIFISET with a draft
cannot be "joined but not saved" any more: an error means nothing happened.

Not covered: a reset while a drive's folder has to be mounted again takes as
long as after an F3 mount. 

Tests: `tests/unicard_sim/draft.cpp` (every allocation of a change fails
once), `drives_real.cpp` (discard and reset with the real devices),
`tests/flash_full` (a SAVE on a full `flash:/`, real FatFS),
`tests/clock_tz/clock.cpp`.

## The place, and loaded settings (issue #59)

The Config page is a form (`src/setup_page_config.cpp`) whose rows change the
draft; only *Check for problems* is the program's (`config_check()` in
setup.c). `UnicardDevice` holds three more things beside the text:

| | Meaning | Ends with |
|---|---|---|
| `place_` | the volume the next SAVE writes to, 0 = the one in use. `draftPages()` adds the Config page's bit for it; it needs no text, so a change of place alone costs no heap | SAVE, choosing the old place, DISCARD, reset |
| `loaded_` | the text came from `mzpico.bak` or the default file | SAVE, DISCARD, reset, or when the text says the same as the file again |
| `restart_due_` | loaded settings were saved, the card still runs with the ones before | the restart |

- **Loading does nothing but replace the text** (`draftLoad`). The records of
  what earlier changes did at once stay, so DISCARD still takes those back.
  A later change of a slider or a drive acts at once and is recorded as ever.
- **What a Z80 reset gives the drives.** SAVE normally hands the drives the
  new configuration. While `loaded_` or `restart_due_` they get what the
  Drives page gave them (`drives::saved(text, true)`), field by field: disk,
  protection and folder format as they were applied (`g_touched`, also a disk
  that did not open), the untouched ones as before. The text is not asked: a
  disk picked before the loading is not in it. In the same way a change made
  while loaded settings wait (`applied(..., waits)`) does not bring the
  drive's other loaded fields into effect. The Drives page says
  "After a restart: x" for a drive that will change.
- **WiFi's way back.** The record is normally the file's network. While
  `restart_due_` the file names one the card is not on, so
  `cloud_wifi_remember(nullptr, nullptr)` records the one in use, and an
  unreadable password stays marked as such.
- **Default settings** take `[cloud]` `wifi_ssid`, `wifi_password_enc` and
  `wifi_password` over from the draft or the file, the scrambled value as it
  is; a plain one is scrambled as when Setup opens. Also on boards without
  WiFi: the SD card may go back to one that has it.
- **`previous`** is the `mzpico.bak` of the volume in use, not of the place
  chosen for the next save: it is what the current settings replaced.
- INICHECK reads the draft and `draftPath()`, and is told which file will be
  gone after the save (`gone`), so it judges what boot will find then. If only
  the place changed and the file in use cannot be read, it answers the FatFS
  error, as SAVE would.
- The place is not offered when the other volume does not answer; a volume
  that was not mounted at boot is not asked (the SD driver's timeout).

### Writing the file (issue #59)

FatFS cannot swap two files in one step. `ini_edit::store`:

| Step | If it fails | Left on the volume |
|---|---|---|
| 1 write `mzpico.ini.tmp` | the `.tmp` is deleted | `.ini` and `.bak` as before |
| 2 delete the old `mzpico.bak` | the `.tmp` is deleted | `.ini` as before, and the `.bak` that would not go |
| 3 `.ini` -> `.bak` | the `.tmp` is deleted | `.ini` as before; the old `.bak` is gone |
| 4 `.tmp` -> `.ini` | `.bak` goes back to `.ini`, the `.tmp` is deleted | `.ini` as before. If the way back fails too: `.bak` complete, and `.tmp` |
| 5 (away from `sd:/`) `sd:/mzpico.ini` -> `sd:/mzpico.bak` | error 22 | `flash:/mzpico.ini` new, `sd:/mzpico.ini` as before and in use |

In every case the draft is still there and SAVE can be sent again: with no
`.ini` the retry leaves the `.bak` alone, and a new file that is already in
its place is not written a second time (it would become its own backup).
Power-off between 3 and 4 leaves only the `.bak`; boot does not look for it.

A rename needs no room, so the `.bak` costs none while saving. When the
`.tmp` does not fit, and would without the old `.bak`, that one is deleted
first; if it does not fit even then nothing is touched. Writes of a single
key (SETCONFIG without a draft: the explorer; the password; `ini_move`) use
the same steps with `mzpico.ini.old`, deleted at the end: they do not push
the previous settings out of `mzpico.bak`.

Tests: `draft.cpp` lets every FatFS call of a save fail, once and from there
on; `tests/flash_full` runs saves and moves on the real FatFS with 0-8 free
clusters and cuts the power at every sector write.

## The file picker

`pick_file()` in setup.c, FORM op 4 (`src/setup_picker.hpp`, the scan in
`UnicardDevice::cmdFormDir`). `CR` on a `W_FILE` row opens it; the row's
`aux[0]` is the accept class:

| aux[0] | Files listed | A directory can be picked | Specials (in the volume list) | Used by |
|---|---|---|---|---|
| 0 any | all | no | - | `[ramdisk]`/`[pico_rd]` `image` |
| 1 | `.dsk` | yes | - | `[fdc]` `image_diskN` |
| 2 | `.mzq` | yes | - | `[qd]` `image` |
| 3 | `.mzf` `.m12` | no | `@menu` `@explorer` | `[sramdisk]` `image` |
| 4 | `.mzf` `.m12` `.dsk` `.mzq` | no | `@menu` `@explorer` `@setup` `@basic` | boot menu targets (#29) |

`pick::accept_for(type, key)` maps the catalog's path keys; a page builder
of its own sets `f.aux[0]` directly.

Where the work is done, and why:

- **The card sorts and filters; the Z80 holds one window of 14 entries.**
  The explorer's way (the whole listing on the Z80, 37 bytes an entry,
  sorted there in O(n²)) does not fit setup and would bring `list_dir` and
  the sort back (`-DMZ_SETUP` leaves them out). The earlier card-side sort
  kept every record on the heap and was removed for starving FatFS on W
  builds.
- **A window is found in one pass with no memory per entry.** The request
  names an *anchor* entry and a mode: the first window, the 14 entries after
  the anchor, the 14 before it, the window at it, or at the first name that
  begins with a text (the letter jump). The scan keeps the 14 best
  candidates in the 15 x 67-byte answer buffer (insertion into a sorted
  array) and notes whether anything lies before or after them. So the Z80
  pages by sending its own first or last entry back, the card keeps nothing
  between calls, and a directory of any size costs the same RAM on both
  sides. Order: `..`, directories, files; names without case.
- Second passes: "before" with fewer than 14 entries answers with the first
  window (cursor on the entry before the anchor); "at" near the end answers
  with the last window (cursor on the anchor); "at" with nothing there (the
  ini names a file that does not exist yet) answers with the first window;
  a jump is find + at.
- **The directory "" is the list of volumes** (`sd:`, `flash:`; never
  `cloud:`) plus the class's special values as files, so the Z80 has no
  volume or `@menu` code: a value is always directory + name, and `..` in a
  volume's root leads there.
- **Paths that cannot be values are not offered**: the form editor holds 63
  characters, so entries with directory + name longer than that are skipped
  and counted in the header's message.
- Cost of a window: one `f_readdir` pass over the directory under one
  EXWAIT hold (two for the cases above), bounded at 4096 entries per pass.
  Not measured on hardware yet: a directory of thousands of files on a slow
  SD card is the case to try (see the test list in the PR).

On the Z80 the picker costs 3.7 KB (`__tail` 0x7719 -> 0x8589: 2.4 KB of
code, 0.1 KB of texts, 1.1 KB of variables - the window is 938 bytes);
19.1 KB stay free below the stack.

For the pages to come: a list page gets the picker for free (give the row
`W_FILE` and `aux[0]`; the choice arrives as an ordinary SET with the path,
"" for none). Code of its own calls `pick_file(v)` with the row's FIELD
record in `cur` and `v[64]` holding the current value; 1 = `v` is the
choice. The picker draws over rows 2-21 of the page, so the caller loads
its page again (`form_set` does; `form_edit` does it after a cancel).

## Core-1 stack

The FORM handler and everything it calls run on core 1 inside the unicard
data-port handler: 4 KB for all of it. The layout, the budget, the depth of
every Settings path and the tool are in [core-stacks.md](core-stacks.md);
the deepest is a Drives change made at once while the folder that was in the
drive still has files to write: 2568 bytes. What keeps it there:

- A page in a file of its own is called from the dispatchers
  `form::build()` / `form::plan()`, not from under `build_here()` /
  `plan_here()`, whose frames the built-in pages need.
- `cmdForm` (88 bytes) keeps its page name, header and `Plan` static and
  resets the plan in place (`Plan::reset()`: `p = Plan()` builds a second
  one, ~200 bytes, on the stack). A new field of `Plan` must be cleared
  there: a `move` left behind would be run again by the next change.
- The Drives page keeps its `Drive` records static; its live mount starts
  160 bytes deeper than FDDMOUNT's.
- `core1.py` has a row per page and per kind of change; the row sinks,
  `drives::live` and the SRAM card page's base builder are modelled there.

## Testing

- `tests/unicard_sim/run.sh` — the protocol against the real `unicard.cpp`
  and `setup_form.cpp` on the PC (section 12h; the picker's windows: 12i;
  the pages: 12j-12m; these write at once, `draft.cpp` is the same with
  Settings open), then `forms.cpp` once per
  board class (Frugal, Deluxe, each with and without Pico W; also which page a
  change belongs to): the forms are
  compiled for one board, so the Devices page of the default ini and the
  port rules are checked in four builds.
- `forms_sram.cpp`, per board class: the SRAM card's rows (issue #43);
  the writes through the real `FORM` command are `sim.cpp` section 12m.
  `tests/sram_probe/run.sh`: the ROM's SRAM probe, load and save against
  the real `sramdisk.cpp` for each setting the rows offer.
- Screens: mz800emu with the card bridge (`tools/mzpico-screens` in the
  mz800emu-mzpico tree) runs the real setup against the real `unicard.cpp`.
  The conversion was checked by walking the old and the new program through
  the same keys and comparing the text screen after every step, characters
  and colours: 146 steps, identical except the corner noted in the
  changelog (a section with more keys than the list holds).
