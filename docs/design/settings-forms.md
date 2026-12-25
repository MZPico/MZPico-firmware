# Settings forms

How the Settings program (`@setup`, `external/manager/setup.c`) gets its
pages since issue #26. The user-facing description is
[../settings.md](../settings.md); the record layouts are in
`src/setup_form.hpp`.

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
| end of the program (`__tail`) | 0xC650 | 0x7719 |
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
| 3 SET | Changes the row `key` of `section`; `n` = what to do (0 write `value`, 1 next/toggle, 2 back to the default, 3 "may this new key be added?") | 63 bytes: code (0 done, 1 refused), row to select, msg[29], name[32] |
| 4 DIR | One window of the directory `page` for the file picker: `section` = what the row accepts, `n` = mode and anchor kind, `key` = the anchor name | 67-byte records: a header (version, flags, count, cursor, hint[29], msg[29]), then up to 14 entries: kind, size[6], name[60] |

Design points:

- **The row text is composed by the card**, column layout included. The
  Z80 prints it; it knows nothing about ini keys, types, defaults or
  ranges. That is what makes a new page free on the Z80.
- **Rows are small, details come on demand.** The Z80 keeps 30 rows of 33
  bytes. Section, key, the text an editor starts with and the two help
  lines arrive with FIELD when the cursor reaches a row (one round trip per
  cursor move).
- **Nothing is cached on the card.** Every call reads the loaded
  `mzpico.ini` again (it is at most 16 KB), so the rows always show the
  file. After a SET the Z80 loads the rows again.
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
a …". Row flags: 0x01 dim (a default, not in the file), 0x02 pan slider,
0x04 set in the ini, 0x08 locked (edit[] says why), 0x10 applies at once,
0x20 advanced, 0x40 the menu needs it, 0x80 not in the catalog.

## Pages today

| Page | Rows | Used by |
|---|---|---|
| `card` | info rows built from the CARDINFO record | Card |
| `sound` | one slider per level of the psg/ctc sections this board runs (aux: AUDIOSET control, test channel, PSG port) | Sound |
| `ini0` | the sections, as the Options page shows them before CR | Options |
| `ini` | the sections with descriptions, "Add a section..." | Options, entered |
| `types` | section types that can be added; SET adds one | Options → Add a section |
| `=<section>` | the keys of a section: the catalog's (`src/ini_catalog.cpp`), then the file's own, "Add a key..." | Options → a section |
| `Devices` | one link row per device: name, on/off, base port (issue #31) | Devices (a `K_FORM` page) |
| `dev=<section>` | one device: its switch, its base port, a link to `=<section>` | Devices → a device |
| `net` | `[cloud] net_relay`, `net_port` (Pico W) | WiFi → `A` |
| `Menu` | one link row per `[menu]` entry, "Add an entry...", "At power-on" (issue #29, `src/setup_page_menu.cpp`) | Menu (a `K_FORM` page) |
| `menu=<ini key>` | one entry: Key, Name, Starts, Move up, Move down | Menu → an entry |

Hand-written on the Z80, on purpose: the WiFi scan and connect dialog, the
Clock page and its dialogs, the Config actions and restart, and on the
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
  For a device that is switched off, a new port is written with "Saved, but
  … uses …"; switching it on is then refused. `=<section>` (Options) writes
  and says the same sentence: it stays the editor for everything the file
  allows.
- **Not in the file** is shown as off; switching on writes `enabled=true`,
  which creates the section at the end of the file (registration order: it
  is last on a shared port). Switching on a section that exists removes its
  `enabled` key, as on Options.
- The ini check (issue #32, `INICHECK` 0xB3) has the same port table as
  `IniDevPorts`; `DevPortInfo` copies its layout so one of the two can go
  once both are merged.

The WiFi page's `A` opens the form `net` with `form_open` — the same few
lines any hand-written page needs to show a form of its own.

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
- **A second write.** `Plan::wkey2`/`wval2`: a second key of the same
  section, written after the first. The Menu page used it for a key change
  until issue #44 (now a rename in place, below) and no page uses it today.
  After a key change the page `menu=<old key>` is an empty page (no error):
  the Z80's `form_run` falls back to the list.
- **The menu's copy.** The firmware keeps `[menu]` parsed in RAM
  (`picoConfig`, what GETCONFIG serves to the menu program);
  `applyConfig` -> `setConfigKey` updates it with every write, in the
  file's order (a replaced key in place, a new one at the end), and
  `moveConfig` does the same for a move or a key change. So the page
  needs nothing of its own for "the menu shows it at once"; the sim checks
  GETCONFIG after every kind of change. Keys are written lower case, as
  iniparser keeps them in RAM.
- **The rules** are menu.c's, restated in `setup_page_menu.hpp`: the key is
  `toupper(key[4])`; F Q C M are built in and win over an ini entry; `key_s`
  takes S and hides Settings, so the page refuses to create one (an existing
  one is listed with what it does and can be moved); 13 entries
  (`MAX_MENU_ITEMS` 18 = F Q C M + 13 + Settings); 24 characters of name;
  name|target at most 63 (GETCONFIG's value field).
- **The order** (issue #44): see [Moving a line](#moving-a-line-issue-44).
- Known, not touched here: `rewrite_ini` appends a new key after a comment
  block that follows the section's last key, even when that block belongs
  to the next section header (the default ini: a new `[menu]` entry lands
  under "; SRAM memory card ..."). The file still parses the same.

## Moving a line (issue #44)

The boot menu shows the `[menu]` entries in file order, and `rewrite_ini`
can replace, drop or append a key but not move one. `src/ini_move.{hpp,cpp}`
adds the two operations that keep a line's place:

- **SWAP** `a`, `b`: the lines of two keys of a section trade places.
- **RENAME** `a` -> `b`: the line of key `a` gets the name `b` where it
  stands; its value stays (or, with a value given, is replaced - then the
  line's trailing comment goes, as with `rewrite_ini`).

What moves is a line's text without its line end: indentation, spacing
around `=`, quoting and trailing comment travel with it, the line ends
(CRLF, LF, none on a last line) stay in place, and every other byte of the
file is copied as it is - comments between entries do not move with them. A
key written twice is treated as iniparser reads it and as `rewrite_ini`
leaves it: the first line's place, the last line's text, the others go.
Section headers and key lines are recognised by `rewrite_ini`'s rules. The
file is written the same way too (the whole text to `mzpico.ini.tmp`, the
old file removed, the new one renamed - the same short window between
remove and rename), with heap buffers and the device's `fno_`; a file above
16 KB is refused; a text that would not change is not written.

`UnicardDevice::moveConfig` calls it and then makes the same change in
`picoConfig` - after the file, so a failed write leaves both as they were
(`setConfigKey` changes the copy first). `Plan::move` (1 swap, 2 rename)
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
- Stack (Deluxe 2M W, `-fstack-usage`): `cmdForm` 376 and
  `menu_page::plan` 248 are as they were; `plan_move` has a frame of its
  own (56 bytes, no copy of the menu, no printf) that is never on the stack
  together with `load` (216). The write is `cmdForm` -> `formMove` 24 ->
  `moveConfig` 72 -> `ini_move::file` 136 -> FatFS, 56 bytes less under
  FatFS than `applyConfig` -> `setConfigKey` -> `rewrite_ini`.
- Not done: after a move, back in the list the cursor is on the row the
  entry had when it was opened, not on the entry (`form_link` restores the
  row number). Following it needs the Z80 to look the row up again.

## Adding a page (issues #27–#31)

1. Add it to `form::pages()` with kind `K_FORM` and its label (8
   characters; the label is also the page name) and, if it is not for every
   board, the board filter.
2. Write a builder in `setup_form.cpp` and call it from `form::build()`. A
   list page sets `PF_LIST` and a title; each row gets its text (use
   `two_col`), widget, flags, section and key, the editor's start text and
   the help lines.
3. Handle its rows in `form::plan()` if they are not plain catalog keys of
   one section (the `=<section>` code is the model).
4. Add checks to `tests/unicard_sim/sim.cpp` (section 12h).

The Z80 already shows such a page in the page list, draws it, and runs
`form_run` on CR (cursor, CR edits by widget, DEL = default). Hooks left
for the pages to come:

- **File picker (#27)**: done, see [The file picker](#the-file-picker). A
  `W_FILE` row sets `aux[0]` to what it accepts and `form_edit()` does the
  rest.
- **Applies at once vs after restart (#28)**: the message comes from the
  card ("Saved: restart on Config" today); a live row does its work in the
  SET handler in `unicard.cpp` after `applyConfig` (as the time zone does)
  and answers "Saved". `F_LIVE` marks such rows.
- **Board-dependent pages**: the page list comes from the card.
- **Advanced rows (#30)**: `F_ADV` is in the row flags; the Z80 can skip
  such rows until asked (row numbers for FIELD stay those of the full
  list). Not acted on yet.
- **Actions**: a `W_ACTION` row returns from `form_browse` with CR like any
  other; a page with actions of its own needs a few lines in setup.c.
- **Sub-pages**: a `W_LINK` row whose key is a page name; `form_run` opens
  it (see Devices above). A hand-written page opens a form with
  `form_open(name)`.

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

## Testing

- `tests/unicard_sim/run.sh` — the protocol against the real `unicard.cpp`
  and `setup_form.cpp` on the PC (section 12h; the picker's windows: 12i).
  and `setup_form.cpp` on the PC (section 12h), then `forms.cpp` once per
  board class (Frugal, Deluxe, each with and without Pico W): the forms are
  compiled for one board, so the Devices page of the default ini and the
  port rules are checked in four builds.
- Screens: mz800emu with the card bridge (`tools/mzpico-screens` in the
  mz800emu-mzpico tree) runs the real setup against the real `unicard.cpp`.
  The conversion was checked by walking the old and the new program through
  the same keys and comparing the text screen after every step, characters
  and colours: 146 steps, identical except the corner noted in the
  changelog (a section with more keys than the list holds).
