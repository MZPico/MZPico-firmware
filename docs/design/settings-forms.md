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

Hand-written on the Z80, on purpose: the WiFi scan and connect dialog, the
Clock page and its dialogs, the Config actions and restart, and on the
Sound page the slider drawing, the live preview (AUDIOSET), the test tone
and save-on-leave.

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
- Screens: mz800emu with the card bridge (`tools/mzpico-screens` in the
  mz800emu-mzpico tree) runs the real setup against the real `unicard.cpp`.
  The conversion was checked by walking the old and the new program through
  the same keys and comparing the text screen after every step, characters
  and colours: 146 steps, identical except the corner noted in the
  changelog (a section with more keys than the list holds).
