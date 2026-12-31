# Web interface (Pico W)

Status: **design, not built**. Written 2026-12-29, revised the same day
after two reviews, and **revised again 2026-12-30** after the hardware spike
(#87) and the rule that came out of it - see "The rule" and, at the end,
"History of this document". Target: the release after v0.8.0, in steps with
a test build after each.

The card gets one web application for configuration and operation: everything
Setup does, plus files, drives, the boot menu, firmware update and
diagnostics, from a browser on the same network. It grows out of what is there
already: the small HTTP server of `src/rest_api.cpp` and the file upload of
[receive-files.md](receive-files.md).

Decided (Martin, 2026-12-29):

1. Configuration in the browser shows **the Setup pages**, from the same
   engine ([settings-forms.md](settings-forms.md)) wherever the engine has
   the page; no second design of the forms.
2. A password is **mandatory at first use**.
3. All steps of the table below go into the next release (the tape deck,
   step 5, if its hardware check is good).
4. The page lives **in the firmware only** (no override from the SD card).
5. (2026-12-30) **The card holds the Z80 by /WAIT only while a device is
   handling a request the Z80 made, never on its own.**
6. (2026-12-30) What must work while a program runs is done **by core 0**:
   status, the log, and the tape deck playing a tape that was inserted
   before. Everything else waits for the MZ-800 to be in the menu, the
   explorer or Setup.

## What others do

Studied 2026-12-29 through summaries of their repositories and documents;
figures are theirs and not re-measured.

| Project | Built how | Taken from it |
|---------|-----------|---------------|
| SAPI DPI (Pico 2 W) | one HTML page (56 KB gzipped) in the firmware, own HTTP server on lwIP, polling, every action one console command | the single page, a file manager, the ini editor with a backup, a banner for ini errors, a required request header against other websites |
| FujiNet | pages rendered on the device from templates, forms | the drive slot view (mount, eject, swap), "restart needed" per setting |
| Ultimate64 / II+ | API first, documented; small page | route grammar, "run the file I am sending", an API others can build on |
| ESPHome web_server v3 | the device describes itself, the page renders it; events pushed | self-description (we have it: the forms); refusing requests of another origin |
| Minnow Server | one page, then one WebSocket | few connections; challenge and response instead of a password on the wire |
| Tasmota, WLED | small pages, a console, backup and restore of the config | backup and restore |

None of them serves HTTPS from a device of this size. All say: home network
only. So do we.

## What the card has

- **The HTTP server** (`rest_api.cpp`, core 0, port 8080): one request head of
  at most 2 KB per connection, JSON answers, `GET /` = the Receive page,
  `/api/status`, `/api/heap`, `/api/ramdisk...`, `/api/command`,
  `PUT /api/receive`. **No login and no origin check**: a web page open in a
  browser on the same network can call `/api/command` and the RAM disk
  actions today. (Uploads are protected differently: they are refused unless
  Setup's Receive page is open on the MZ-800.)
- **The forms** (`src/setup_form.cpp`): `form::pages()`, `form::build(ctx,
  page, header, sink)` and `form::plan(ctx, page, act, section, key, value)`
  compose the *generic* Setup pages as rows (widget, flags, text, the ini key,
  the editor's start text, two help lines) and take their changes: Card,
  Sound, Drives, RAMdisk, Menu, Config, Devices and their sub-pages, Receive,
  Update. Changes go into a draft ([settings-forms.md](settings-forms.md));
  SAVE writes `mzpico.ini`, the ini check runs before a restart.
  **Not in the engine**: the WiFi page (scan, join, status), the Clock page,
  the Exit page (check, save, discard, restart) and the Sound page's live
  test tone are code of the Z80 program, driven by Unicard commands
  (WIFISCAN, WIFISET, the clock commands, INICHECK, SAVE, RESTART, AUDIOSET).
  The functions `build`/`plan`/`pages` are free of device state; what calls
  them is not: `UnicardDevice::cmdForm` and the draft use the command object's
  buffers, its one open file and its stream (`unicard.cpp`,
  `unicard_draft.cpp`), and reading the ini is refused while the Z80 has a
  file open.
- **The server's limits**: `rest_send_response` takes the body's length with
  `strlen` and writes it with one `tcp_write` - a body over the send buffer
  (11.7 KB) or with a zero byte (gzip) cannot be sent, there is no `tcp_sent`
  callback, and nothing caps the number of connections (each is a 2 KB
  `calloc`). lwIP takes its memory from the system heap (`MEM_LIBC_MALLOC`),
  so every queued byte is heap; TCP control blocks are 5, shared with the
  cloud client.
- **Space**: 194 KB of flash free on Deluxe W, 204 KB on Frugal W (v0.8.0 +
  the size work, release compiler). RAM is tighter: the heap of a Deluxe W is
  128 KB before devices, lwIP has `MEM_SIZE` 4000 and 8 pool buffers.
- **Stacks**: 4 KB per core; core 0's WiFi thread is near that already
  ([core-stacks.md](core-stacks.md), issue #46).

## Who does what, and when

### The rule

Only core 1 touches the ini, the draft and the devices, and everything that
writes to storage; and core 1 works **only while the Z80 waits for it**,
inside a port access, held by EXWAIT. Between accesses it spins in
`listen_loop`, whose idle branch must stay as short as it is.

The first version of this design let core 1 take time by holding the Z80 on
its own ("a stolen slice"). The spike (#87, PR #96, not merged) showed that
this works on the hardware - and it is **not done**:

> Holding the Z80 by wait is acceptable only when a device is handling a
> request. Not outside it. (Martin, 2026-12-30)

What the spike measured, for the record (one machine, room temperature, the
diagnostic build and `tests/make_memtest_mzf.py`):

| Question | Result |
|----------|--------|
| core 1 holding the Z80 by itself | works: 100 holds of 1 ms, all caught in a memory cycle, RAM test clean |
| how long the RAM keeps its content without the Z80 running | clean at 2 ms ... 200 ms (100 holds each), 500 ms and 1 s (30 each); probably clean at 10 s, garbage at 30 s. Refresh stops with the Z80; retention 10-30 s |
| a real SD read in one hold | the root of sd:/, 43 entries: 5.1 ms average, 6.0 ms at most |
| a game with music | 1 ms x 20/s: not noticed; 5 ms x 20/s: noticeably slower (10 % of the time), otherwise correct |
| a port access in flight when the hold began | caught 9 times, all continued correctly - too few to call proven |

Not measured: a reset during a hold, work riding on a floppy or Quick Disk
access, rdrtest under holds.

### The split

| | Core 0 | Core 1 |
|---|--------|--------|
| owns | the web server, sessions, the status snapshot (a copy core 1 publishes), the log, **the tape deck** (an audio source: audio runs on core 0) and **the sectors of a leased file** (new: "Core 0 reads a leased file") | FatFS and everything in it, the ini and its draft, Setup's engine, the mounts, the firmware update |
| works | always | while the Z80 is in a port access of the card |
| so the browser can | at any time, also while a program runs | only while the MZ-800 is in the menu, the explorer or Setup (they poll the card) |

For the user:

| Always | Only with the MZ-800 in the menu, explorer or Setup |
|--------|------------------------------------------------------|
| status, what is mounted | all Setup pages, save, discard |
| the log | browse folders, download, upload, delete, rename, new folder |
| the tape deck: play, pause, rewind, pick a block of the inserted tape | insert a tape; mount and eject images; the boot menu |
| restart the card | the firmware update (the check for a new version: always) |

The page shows which half is there: the snapshot says "the MZ-800 is in the
menu / is running a program", and the right half's controls are greyed with
that reason instead of failing.

### Jobs for core 1

A request of the right half becomes a **job** for core 1. One job at a time.
Core 0 writes the request (an operation code and its arguments, at most a few
hundred bytes) and publishes a request number; core 1 writes the answer into
a shared buffer of 4 KB and publishes "answered" (one writer per field,
numbers instead of locks, core 1 never waits for core 0 on this channel - as
in [receive-files.md](receive-files.md)). Long answers and file bodies go in
**slices**, and the job keeps a cursor.

**Core 1 runs a slice inside a command of its own**, a new Unicard command
"idle poll" that the manager's programs send while they wait for a key
(`external/manager`: the menu and Setup get it, 20-50 a second; the explorer
sends it in place of its WiFi status read, which the answer includes). The
work is then the request itself: the Z80 asked the card "anything to do?" and
waits for that. A slice does **not** hide in the status read of whatever
program happens to talk to the Unicard ports - MZIX or a loader would get
somebody else's SD write inside its read. The command also tells the card,
without guessing, that the MZ-800 is in one of our programs, and carries the
answer "start this file" for step 4.

A slice is one storage operation and is sized by the volume: 4 KB on sd:/,
one 512-byte sector group on flash:/, where a write is sector erases and a
map sync (over 100 ms for 8 KB). The keyboard scan must not lose a short key
tap to a slice: the poll is sent right after a scan found nothing new.

Work riding on accesses to *other* devices (a floppy read of a game that
asks for the next disk) fits the rule but stretches a transfer the program
times itself; it is **not planned**. A disk swap from the browser waits for
the menu or explorer, like the rest of the right half.

What a job may touch. The first plan was to move the draft and the reading of
the ini out of the Unicard command object into a module of their own. Built
otherwise (step 0c, #88), for a reason found in the code: the draft, the FORM
command and what a change does to the running card (drives, WiFi, sound, the
clock) are some 500 lines woven into that object, and they are the
best-tested code of the card. So they stay, and **a job runs the device's own
code** (`mz_devices/unicard_web.cpp`):

- a job runs inside IDLE - a command of the same device. The Z80's command
  before it is over and it waits for IDLE's answer, so the command's buffers,
  its record and its stream are free; IDLE sets its own answer afterwards;
- what outlives a command is not touched behind the Z80's back: a file the
  Z80 holds open (its `FIL` is what the ini is read with: the job answers
  "the MZ-800 has a file open, try again"), and the draft, which has an
  **owner** (below);
- the job module's own state (the folder listing's `DIR` and `FILINFO`) are
  its statics: the 4 KB stack.

What the protocol needs beyond Receive's:

- a **request number from the browser** on every changing call, so that a
  repeated POST is answered from the last result and not done twice;
- **cancel**: a browser that disappears mid-upload leaves a job with an open
  file. Core 0 marks it dropped (connection lost, 30 s of silence); core 1
  closes the file at its next slice. A Z80 reset cancels the job;
- Receive's one-way ring becomes the job module's file buffer, and Receive's
  page a user of it.

### Core 0 reads a leased file

What must be read while a program runs is one thing: the tape in the deck
(about 150 bytes a second). For that, **core 0 never calls FatFS**. The
filesystem stays single-context, as it is built (`FF_FS_REENTRANT` 0, the
window and FAT state of a volume, the open-file table, the current
directory), and nothing can damage a file.

- **The lease.** When a tape is inserted - a job, so at menu time - core 1
  resolves the file to its list of cluster runs on the card (the fast-seek
  table FatFS already builds, `FF_USE_FASTSEEK`), and hands core 0 that list
  with the file's size: start sector and length per run, a bounded number of
  runs (a file in more pieces is refused: "copy it to the card again").
  No file handle stays open: an open handle would make FatFS refuse core 1's
  own writes, renames and deletes of that file, and some of those paths do
  not report the refusal (a Quick Disk save over it would be lost).
- **The read.** Core 0 reads raw sectors of the lease through the SD driver,
  which is serialised by its own mutex already. Core 1 finding that mutex
  taken waits for one sector read (about a millisecond) - inside a port
  access with the Z80 held, or, in the two places core 1 touches storage
  outside one (the flush of a Z80 reset, a card restart), for that same
  millisecond.
- **Staleness.** Every write core 1 makes to the volume bumps a generation
  number; a lease remembers the one it was made under and is dead when they
  differ (the tape stops: "the card was written to, insert the tape again").
  Coarse on purpose: correct without knowing which clusters moved.
- **sd:/ only.** A tape on flash:/ is copied to RAM at insert (if it fits) or
  refused.
- **The reset escape hatch** flushes from an interrupt on core 0 and would
  meet the SD mutex held by the very thread it interrupted. The reset
  interrupt is masked while core 0 holds the mutex (one sector), and taken
  right after.
- **Core 0's stack**: a raw sector read needs the SD driver's depth only, not
  FatFS's. To be measured against [core-stacks.md](core-stacks.md) (#46); if
  it does not fit, the read runs on a static stack of its own, from the main
  loop, never from an lwIP callback.
- **Audio**: core 0's main loop also refills the audio buffers, every
  2.9 ms, and an SD read busy-waits. The bound: **one 512-byte sector per
  pass of the main loop**, `i2s_audio_poll()` before and after it; a sector
  read is about 1 ms, so the sound chips keep their buffers. A wait for the
  SD mutex is not bounded by this (core 1 may be in a long write): the wait
  is a try, not a block - no mutex, no read this pass. The step that builds
  the lease measures the longest pass and counts audio underruns on
  hardware. The tape itself must not depend on the main loop being on time
  at all (see the tape deck).

**Not planned, and what it would take**: browsing and downloading at any
time means FatFS itself called from core 0 - a lock at FatFS level
(`FF_FS_REENTRANT` with mutex hooks, not one at the sector layer), a timeout
path at every call site on core 1, handles never kept between operations,
the escape hatch changed in two places (the flush from the interrupt against
a lock held by the thread, and core 1 parked inside a flash write that holds
the volume lock), and waits in core 1's reset path that a failing card can
stretch to seconds. A review of this document found that list; it is why the
lease was chosen.

## The page

One HTML file with its CSS and JavaScript inside, no framework, nothing
loaded from the internet, minified and gzipped at build time into a C array
(`scripts/gen_web_page.py`; the browser unpacks gzip, the card only sends
bytes). Budget: **30 KB gzipped**; the build fails above it. English only at
first; texts in one table so a second language is a table.

The server gets a **streaming sender** for it (and for downloads): a body
given as pointer and length, written as the send buffer has room, continued
from the `tcp_sent` callback, with `Content-Encoding: gzip`; and a cap of
**three connections** (a fourth is refused).

It is a single-page application: after the page itself the browser makes
JSON calls only. It polls `GET /api/v1/status` every 2 s (no WebSocket, no
event stream at first: a held connection costs one of very few).

Sections: Status, Setup, Files, Drives, Boot menu, Tape (Deluxe), Update, Log.

## The API

`/api/v1/...`, JSON, documented in `docs/web-api.md` so that others can build
on it. Grammar after the Ultimate: `GET` reads, `POST <noun>:<verb>` acts,
`PUT` sends a file. Every answer has `ok` and, when not ok, `error` (a code)
and `text` (for the user).

| Call | What | Time |
|------|------|------|
| `GET /` | the page | core 0 |
| `GET status` | the snapshot | core 0 |
| `POST session:hello`, `session:login` | see Security | core 0 |
| `POST session:pair`, `session:password` | the pairing code is shown by Setup; the password is stored in the ini | job |
| `GET setup/pages`, `GET setup/page?name=`, `GET setup/choices?page=&row=` | `form::pages`, `form::build` with every row's whole field, a row's values (read-only) | job |
| `GET wifi/scan` | the networks in reach | core 0 |
| `POST wifi:join`, `POST clock:set`, `POST sound:test` | the special pages: what WIFISET, the clock commands and AUDIOSET do | job |
| `POST setup:set`, `setup:save`, `setup:discard` | `form::plan`, SAVE, DISCARD | job |
| `GET setup/dir?...` | the file picker's window | job |
| `GET config/ini`, `PUT config/ini`, `POST config:check` | download, upload (to the draft, checked), the ini check | job |
| `POST card:restart` | as Setup's restart (`request_card_restart`) | core 0 |
| `GET files?path=`, `GET file?path=`, `PUT file?path=`, `POST files:mkdir`, `:rename`, `:delete` | the file manager; sd:/ and flash:/ (cloud:/ is not in it) | job, sliced |
| `POST tape:insert` | resolves the file to a lease | job |
| `GET tape`, `POST tape:play`, `:pause`, `:rewind`, `:seek` | the tape deck (Deluxe; see Tape deck) | core 0 |
| `GET drives` | what is mounted (the snapshot) | core 0 |
| `POST drives:mount`, `:eject` | floppy 1-4 and Quick Disk, as FDDMOUNT | job |
| `GET menu`, `POST menu:...` | the boot menu, through the Menu page of Setup | job |
| `POST update:check` | is there a newer version (network) | core 0 |
| `GET update`, `POST update:install`, `PUT update/file` | the signed update of [firmware-update.md](firmware-update.md); no second path to the flash | job, sliced |
| `GET log?since=` | the boot and run log (see Log) | core 0 |
| `POST run?path=`, `PUT run` | start a program on the MZ-800 (see Extras) | job + the Z80 |

"job" = only while the MZ-800 is in the menu, the explorer or Setup; else the
answer is `busy` with "the MZ-800 is running a program".

Rules: **no GET changes anything** (today `/api/command` and
`/api/ramdisk/clear` do), every call needs the header of "Security", and a
changing call carries the browser's request number.

The old calls (`/api/status`, `/api/heap`, `/api/ramdisk...`, `/api/command`,
`/api/receive`, port 8080) get the same checks at once. That breaks any
script that uses them without a session - there is no way to keep them open
and safe. They are removed one release later. The new server listens on
**port 80**; 8080 keeps answering for that release.

`card:restart` restarts the card under whatever the MZ-800 is doing; the page
asks first and says so when a program is running.

The file manager refuses what Receive refuses (a folder that is mounted as a
floppy or Quick Disk, a file in use), and treats `mzpico.ini`, its backup and
update files as what they are: the ini goes through `config/ini` only.

### Setup in the browser

**As built (step 1a): the browser gets the Z80's records, not JSON fields.**
The jobs do not build a second view of a page: they lay out the parameters
of the Unicard FORM command as the Z80 sends them, run the device's own
`cmdForm()` / `cmdDraft()`, and return what the command left as its answer -
the ROWS, FIELD, SET-result and picker records of `setup_form.hpp` - as hex
in a small JSON frame (`POST /api/v1/setup:form`, one command a call;
`POST /api/v1/setup:fields`, every row's FIELD record of a page, in slices).
The page decodes the records as the Z80 program does. So a page, a check or
a message that changes for the MZ-800 changes for the browser, and the test
is exact: every page's records from the jobs against the FORM command's,
byte for byte (`tests/unicard_sim`, draft). A row is drawn as the MZ-800
shows it (its 28 characters) with a control beside it that does what the
key does there: Change (CR on a switch or a choice), a field and Set, Do it,
Open, Add, Default / Empty / Delete (DEL).

- **The browser holds the draft only while it has unsaved changes, and the
  card sees to that itself.** The first changing form call takes Setup for
  the browser; when a changing call ends with nothing unsaved (saved,
  discarded, refused, a row that wrote nothing) the card gives it back - in
  the same step, inside one job. The page calls neither `setup:open` nor
  `setup:close`; it shows what the card says (`owner`). Looking at Setup
  keeps nobody on the MZ-800 from anything, and unsaved changes of a window
  that was closed stay for the ten minutes. (Two earlier builds: the tab
  took the draft on opening - the MZ-800 could not mount a disk, open Setup
  or restart for ten minutes; then the page took and gave it by itself - and
  a close could overtake a change already on its way, which the card then
  dropped without a word. Both found by review before any hardware saw
  them.)
- **Save checks first**, as the MZ-800's Setup does before every save
  (INICHECK): what the check finds is the answer (`"error":"check"`), and
  `n = 1` says "save all the same". A wrong port list saved unseen is a card
  that halts at its next start.
- `setup:fields` carries the whole ROWS answer as its head: one job a page.
- A form job is refused while the Z80 reads a list (the FORM command closes
  it) as while it has a file open.
- Values are plain ASCII (the MZ-800 has to show them): the page says so
  instead of sending UTF-8 into the ini.
- Form jobs run **only inside IDLE**. Receive's poll runs the web's jobs too
  (for pairing), and that is the FORM command at work: a second one inside
  it would take its parameters and answer from under it. Refused there.
- Changing needs the draft to be the browser's or nobody's (a SET takes it,
  see above; Save and Discard with nothing unsaved answer `closed`; there is
  no call to open it); reading works with
  Setup closed or open on the MZ-800 (read-only view). The pages Receive and
  Update act on the MZ-800 only.
- **FDDMOUNT from the explorer is refused while a browser holds the draft**
  (`errWEB`): the browser's Drives page mounts what its draft says, and
  dropping the draft puts the drives back to the file's - under a disk the
  explorer had just put in. (The other answer, making the drop leave session
  mounts alone, needs the drives to know two kinds of "current".)
- A browser's Setup ends with its session (logout), not only after ten
  minutes.
- Stack (core 1, by the call graph): the form command entered from IDLE is
  about 230 bytes deeper than from the Z80 - the worst, a Drives row whose
  old folder commits, 2,824 of 4,096 (`scripts/stack_depth/core1.py`, rows
  "idle:").
- If the check cannot run (no memory for it), Save says so and "all the
  same" saves: as on the MZ-800, a card that cannot check must not keep
  anybody from saving.
- **Not in 1a**: removing a whole section (DEL on "All settings" on the
  MZ-800); the read-only list of a choice row's values (a choice is a
  Change button, as CR is on the MZ-800 - a deliberate act, not an
  enumeration), the file picker (a path is typed), the sliders of Sound, and
  the special pages WiFi, Clock, Exit's check and restart; `config/ini`.
  Left as they were, from the 0c review: INICHECK from the MZ-800 judges the
  browser's unsaved text; file commands on `mzpico.ini` from the explorer
  are not locked while a browser holds the draft.

The original plan, for the record: **the generic pages** come from the engine. One job, `setup/page`, runs
`form::build` once with a sink that writes each row's whole `Field` as JSON
(widget, flags, the full value - the 28-character row text of the Z80 is a
packing of it, not its source -, section, key, the editor's text, the help
lines). The page renders each widget as a web control: `W_TOGGLE` a switch,
`W_NUMBER`/`W_PORT`/`W_TEXT` an input, `W_FILE` an input with the picker
(`setup/dir`), `W_SLIDER` a range, `W_LINK` a link to the sub-page, `W_ADD`
an "Add" row, `W_ACTION` a button with its question.

`W_CHOICE` needs an addition to the engine: **the list of values, read-only**
(a new call beside FIELD). The values must not be found by sending "next" -
that changes the draft, on the Drives page it remounts the running drive,
and the Menu page's move rows are `W_CHOICE` rows that move an entry. Rows
that act (move up/down, a remount) are shown as buttons, not as selects.

`RES_MORE` ("not finished") is a loop in the page as in the Z80 program: the
same SET again **with the value `+`**. The `*` marks, Save and Discard are
the engine's.

**The special pages** are written for the browser, against jobs that do what
the Unicard commands do: WiFi (scan, the list, join, status - a change of
network cuts the browser's own connection: the page says so, and finds the
card again by name), Clock (set, time zone), Exit (check, save, discard,
restart), and the Sound page's test tone. This is a second implementation of
those four screens, in JavaScript; "one engine" holds for the rest.

A new generic Setup page appears in the browser without work; a new special
one does not.

**One editor at a time.** The draft is one, and it has an owner
(`UnicardDevice::draft_owner_`): nobody, Setup on the MZ-800 (from FORM
PAGES to DISCARD on leaving), or a browser (from `setup:open` to
`setup:close`).

- **The browser's**: everything the Z80 sends that changes the configuration
  - FORM in all its operations, SETCONFIG (the explorer's "add to boot menu"),
  WIFISET, AUDIOSET - answers a new error, `errWEB` (8), which the Z80
  programs show as "Setup is open in a browser". Setup on the MZ-800 then
  shows that line on its Card page and offers Exit. Reading (GETCONFIG, INI,
  INICHECK) stays free.
- **The MZ-800's**: `setup:open` answers "Setup is open on the MZ-800"; the
  browser shows the pages read-only.
- A web draft ends at `setup:close`, at a Z80 reset (as today), or after
  **10 minutes without a changing call** - reading and the status poll do not
  count, so a forgotten tab does not keep Setup away from the MZ-800. The
  server asks for the drop itself; it is a job, so it happens when the
  MZ-800 next polls (while a program runs it waits).
- Receive and the upload of an update file need an open draft today (they
  are pages of Setup): for the browser's draft they come with their steps.

## Security

Plain HTTP on the home network. What can be had, and is:

- **Other websites cannot call the card.** Every call under `/api`, GET
  included, must carry the header `X-MZPico: 1`: a page of another origin
  cannot send it without a preflight, which the card never answers. No CORS
  header is ever sent. An `Origin` header, if present, must name the card.
  This holds for fetch, forms and images; the card opens no WebSocket.
- **DNS rebinding** (a foreign page that makes its own name point at the
  card is then same-origin and can send the header): the `Host` header must
  be the card's address or its `.local` name, else 403.
- **A password, mandatory.** Until one is set, the web interface answers
  only `session:hello` (which says so) and the pairing call. The password is
  set - and set anew when it is forgotten - with **the code Setup's Receive
  page shows while it waits** (`rx::code_ok`, with its limit on wrong
  codes): whoever sets it stands at the MZ-800. No new row in Setup; the
  page that already shows a code for the browser is the one. As the key to
  the whole card the code gets far less for this than for a file
  (`rx::pair_ok`): **three wrong codes per Receive session, counted on both
  ways in** (a wrong code sent with a file tells as much as one sent here; a
  review found the two counters added up to twelve guesses), and that
  session sets no password, with the right code either. Four digits and
  three tries: one chance in 3,333 for somebody on the network who is there
  while the page waits. **One password per session, none once the code
  came with a file, and none after a pairing request with the right code
  that stored nothing** (the card was busy, the ini could not be written:
  press Start again): the code travels in the clear, and who heard it must
  not be able to set the password with it - so set the password first, send
  files after. Whether the card can take the request is answered before the
  code is looked at.
- **The record the card checks is the one it stored.** Core 1 publishes it
  with the snapshot at every store; core 0 takes it from there - not from
  the request that asked for the store. (The first version kept the
  request's bytes in a variable any other pairing request could overwrite,
  with or without a code: a review found that somebody on the network could
  so make the card check *their* password.)
- **The password itself never travels**; when it is set, what stands for it
  does. The browser picks a salt (8 random bytes) and sends the salt and
  H1 = SHA-256(salt || password) with the code (`session:pair`). Logging in:
  `session:hello` gives the salt and a nonce; `session:login` sends the
  nonce and SHA-256(H1 || nonce); the answer is a random token that goes
  with every call in `X-MZPico-Token`.
- **Nonces are not kept.** A nonce is its time, a running number and a MAC
  of both and the asker's address under a key that never leaves the card;
  good for 60 s, from that address, for one login (the card remembers the
  sixteen last used for that minute; with no place left a login waits). Nothing somebody else sends can use up or push out
  the owner's (a table of four, as first built, could be filled from two
  addresses).
- **Sessions**: two; a third login ends the one idle longest; ten minutes
  without a call end one, and twelve hours end any; a token is good from the
  address that logged in.
- **Wrong logins**: the address waits a second. All addresses together get
  five at once and one every two seconds after (a wait per address alone
  ends with the number of addresses) - about 43,000 guesses a day; an
  address that logged in since power-on is held to its own second only, so
  whoever takes such an address gets 86,000 more. The password should not be
  a word. While somebody keeps guessing, an address that has not logged in
  since power-on does not get in with the right password either; the way
  out is at the MZ-800: setting the password with the code is not held up
  and logs that browser in.
- Nonces and tokens are a hash of a pool that never leaves the card, a
  counter and fresh random words (`pico_rand` on this processor is no
  cryptographic generator, and nonces go to whoever asks). The browser needs
  its own SHA-256 in the page (about 1 KB): `crypto.subtle` does not exist
  on a plain-http page.
- **What is stored is as good as the password** (who has H1 can log in). The
  record (salt and H1) is kept scrambled like the WiFi password, `[cloud]
  web_password_enc` (readable by this card only), written to the file at
  once whoever holds a draft - it is no setting of Setup's and is not shown
  on any page. It **never leaves the card**: `config/ini` and the file
  manager will give `mzpico.ini` with this line and the WiFi password - also
  a plain `wifi_password` of a hand-edited ini - blanked, and an uploaded
  ini keeps the stored ones when its own are blank.
- **What needs a session**: everything under `/api/v1/` but hello, login and
  pair, and the old calls that change something (`/api/command`, the RAM
  disk actions). The old calls that only read (status, heap, ramdisk) stay
  open to whoever sends the header: they hold no secret and the tools that
  watch a card use them. `/api/receive` keeps its own key, the page's code.
- **Not protected: someone listening on the network.** Plain HTTP; they
  see everything. In particular they can
  - use a token from the same address (which on a home network they can
    take) for as long as the session lives;
  - try passwords offline against a recorded login (plain SHA-256 is fast;
    a slow derivation is not affordable on this processor);
  - **listening while the password is set, take H1** - which logs in like
    the password until the password is set anew. Set it when the network is
    yours alone; a key exchange at pairing (X25519, or a PAKE keyed by the
    code) would close this and costs code in the card and the page - not in
    this release.
- **Not protected: being kept out.** Somebody on the network can use up the
  three tries of every Receive session (no password gets set), keep the
  wrong-login allowance empty (no new address logs in), or hold the three
  connections. They cannot get in that way. The MZ-800's own Setup needs no
  network.
The page and the docs say so.

SHA-256 on the card runs once per login, in the main loop of core 0, not in
an lwIP callback (stack: [core-stacks.md](core-stacks.md)).

## The name

`mzpico.local` through lwIP's mDNS responder. It needs `LWIP_IGMP`, one more
UDP control block (4 by default; DHCP, DNS and SNTP use them) and timers
(`MEMP_NUM_SYS_TIMEOUT` is set by hand to the internal count + 1): the pools
have to be sized for it, and its cost measured, before it is promised.

**Measured (step 0e, Deluxe W, GCC 13): 11.4 KB of flash, 0.5 KB of static
RAM**, the responder only (no search, no service, no stored packets: a question
that comes in parts is dropped and asked again - its timer could not be
taken off with the responder), one UDP control block and ten timers more; the deepest path found on core 0's
stack grows by about 300 bytes (its answers are built with 256-byte name
buffers on the stack; the mark on the card - the Status section shows it -
is the figure to trust). By the call graph an mDNS packet of anybody on the
network is 2.1 KB deep and a probe for our own name while we probe 3.5 KB
(`scripts/stack_depth/core0.py`, [core-stacks.md](core-stacks.md)) - which
made the escape hatch's flush on top of a deep thread overflow at any mDNS
packet; that flush runs from the top of the stack since (core-stacks.md).
It is in. The name is told again at every connect
and taken off the interface before the radio is shut down. Setup's Receive
page shows it under the address. **Not done yet**: a second card on the
network (`mzpico-<last 4 of the Pico ID>` as a setting) - two cards answer
to the same name now, and lwIP's conflict handling picks who keeps it (the
loser's status still says `mzpico.local`). Nothing announces the name
again when the address changes without a new connect: other machines may
keep the old address for up to two minutes.

The status' signal strength is read by the main loop, every 15 s while
somebody looks, never by the request: the radio's ioctl hands arriving
frames to lwIP, and inside a TCP callback that is `tcp_input` within
`tcp_input` (a review found it before it ran anywhere).

## Memory

- Flash: page 30 KB + card side about 20-30 KB (JSON for the forms, jobs,
  session, file manager glue, mDNS). Target under 60 KB for steps 0-3.
- RAM: no buffer per feature. lwIP's memory is the system heap, so the
  budget is real heap: one request head per connection (2 KB, three
  connections), what `tcp_write` copies (bounded by sending answers from the
  shared buffer without a copy where they are constant, and by the three
  connections), one shared answer buffer of 4 KB that jobs fill in slices,
  the two-way file buffer (taken while a file moves, 4-16 KB), the snapshot
  (< 512 B), two sessions (< 100 B). JSON is written by a small streaming
  writer into the answer buffer; nothing builds a document in the heap.
- A lease: the run list (a few hundred bytes) and one sector buffer on
  core 0; the tape's pulse queue.
- Stack: job code runs on core 1 under the budget of a Unicard command
  (check with `scripts/stack_depth` per job); core 0's request path must not
  get deeper than `rest_parse_and_handle` is today (its `sscanf` goes: #74).

## The snapshot and the log

**The snapshot** is core 1's state as core 0 may show it: what is mounted
where, who holds the draft and which pages are unsaved, whether the MZ-800
is in one of our programs (the idle poll came within the last second) or
running something else. Core 1 writes it when one of these changes, under a
sequence number (written odd, the fields, written even: core 0 reads again
when it saw an odd number or two different ones). Version, board, uptime,
WiFi, heap and stack marks are core 0's own.

**The log.** `printf` goes nowhere in MZ-800 mode today. Each core gets a
1 KB ring of its last lines (one writer each); `GET log` merges them by
time. Boot messages ("device skipped: no memory", ini errors) become visible
for the first time. The page shows a red banner while the ini check of the
last boot had errors.

## Tape deck (Deluxe)

The card's audio output, plugged into the MZ-800's READ jack, plays tape
signals: the way to load **multi-part tape games** and anything with its own
loader, since the card cannot intercept the ROM's tape routines. A feature of
its own (its issue has the details); what it asks of this design:

- it is an audio source on core 0 and is controlled from the browser at any
  time - while the game sits in its tape loop and never touches the card;
- it reads its file through a lease ("Core 0 reads a leased file"); a tape is
  inserted at menu time and then played at any time;
- **it must not depend on core 0's main loop being on time.** Audio is two
  128-frame buffers the main loop fills; when it is late (an SD read, a
  flash operation of core 1 that parks core 0, WiFi work) the interrupt
  plays the old buffer again - a click for a sound chip, 2.9 ms of wrong
  pulses and a checksum error for a tape. The deck needs its pulses rendered
  ahead (a queue seconds deep that the interrupt drains) and an underrun
  counter shown on the page;
- **control is manual**, as with a real recorder on that jack: the MZ-800
  cannot start or stop it (with the jack in use the sense line reads
  "running" - Martin - so the ROM never switches the motor and never waits
  for PLAY). Baseline: the tape keeps running, block after block with a
  pause between, and the page has play, pause, rewind and the block list.
- Formats: MZF (one block) and MZT (several). The standard Sharp pulses
  (about 240 and 460 microseconds; 10.6 and 20 samples at 44.1 kHz, well
  inside the ROM's margin) are rendered by the deck itself; speed and
  polarity are settings.
- The output is shared with the sound chips: tape hard-panned to one stereo
  channel and the chips to the other, or the cable is moved. The mixer
  divides by the number of sources today, so the tape's level would drop to
  a third with both chips present: the tape channel is mixed apart.

Not known yet, to be found on hardware before it is promised: the level and
polarity the READ input needs; whether the ROM's read loop can be recognised
from the memory writes a Deluxe sees (the keyboard strobe it writes while it
checks BREAK - from memory of the ROM, unverified), for an automatic start.

Saving to tape is not possible: the card has no audio input.

## Extras (step 4)

- **Run on the MZ-800**: drop an MZF (or pick a file on the card) in the
  browser and the MZ-800 starts it - when it sits in the menu or the
  explorer, which ask the card "anything to start?" in their idle poll. Needs a small change in `external/manager`. While a program runs
  the answer is "the MZ-800 is busy" (the card cannot reset the Z80).
- **Live text screen** (Deluxe): the memory-write snoop sees writes to the
  text VRAM in MZ-700 mode. Whether a faithful mirror can be kept is **not
  known**: the snoop ring is lossy by design and laps exactly under screen
  scrolls. To be investigated before it is promised; it may end as "not
  possible".
- **The API documented** for other programs (`docs/web-api.md`), with the
  security model.

## Steps and test builds

| Step | Contents | Test build proves |
|------|----------|-------------------|
| 0a | **done** - the spike (#87): holding the Z80 by itself works and is not used | the rule above |
| 0b | the idle-poll command and the job channel (protocol, slices per volume, cancel); the snapshot core 1 publishes; idle polls in the menu and Setup (`external/manager`) | a job runs while the menu idles; rdrtest clean; keys feel as before |
| 0c | the draft's owner (one editor at a time) and the device's entry points for jobs; `setup:open`, `setup:close`, `setup/pages` | Setup on the MZ-800 unchanged; with the browser's draft open it shows "Setup is open in a browser" |
| 0d | the server: streaming sender, three connections, port 80; security (header, Host, pairing code, password, sessions); the old calls behind it | nothing answers without a session; a 30 KB page loads |
| 0e | page pipeline, snapshot, Status section, `mzpico.local` if its cost is acceptable | status is live while a game runs |
| 1 | the generic Setup pages (with the read-only choice list), the WiFi, Clock and Exit pages and the test tone in the browser, ini download/upload/check, restart, one editor at a time | Setup complete from the browser |
| 2 | Files, Drives, Boot menu | file manager and mounts |
| 3 | Update, Log, the ini-error banner | update from the browser |
| 4 | Run on the MZ-800, live screen (investigation), API document | |
| 5 | Tape deck (Deluxe): the lease, the underrun-proof audio path, the deck; after its hardware check of level and polarity | a multi-part tape game loads |

Every step: host tests in `tests/` (the forms as JSON against the same
expectations as `tests/unicard_sim`, the session and header rules, the job
protocol under a two-thread stress as `tests/receive` does), an independent
review of each pull request, and a hardware test build.

## Risks

1. **The lease**: core 0 on the SD bus beside core 1. No file can be damaged
   (it only reads, by sector), but the mutex wait in core 1's reset path,
   the escape hatch and a stale lease have to be shown right, on the host and
   on hardware.
2. **RAM on Deluxe W** with the default devices: the answer buffer and the
   ring come on top of the 5.1 KB the packed images took.
3. **Core 0 stack** (#46): more code under the lwIP callbacks. Requests are
   parsed in the callback as today and answered from the main loop.
4. **Two editors** of one draft: the lock must survive a browser that
   disappears and a Z80 reset.
5. **Page size**: 30 KB is tight for eight sections; the file manager and the
   forms are the big parts.
6. **The refactoring of step 0c** touches the draft and the Unicard device,
   the best-tested code of the card; `tests/unicard_sim` has to hold
   unchanged through it.
7. **Four screens twice** (WiFi, Clock, Exit, the test tone): they can drift
   from the Z80 program.

## History of this document

- 2026-12-29: first version; corrected the same day after an independent
  review and CodeRabbit (below).
- 2026-12-30: the spike of step 0a ran on hardware. Holding the Z80 from
  core 1 on its own works, and is ruled out as a concept; riding on other
  devices' accesses is not planned. The tape deck was raised as a coming
  feature that must be controlled while a game waits for tape. Both together
  moved the work that must be possible at any time to core 0 ("The split").
  A second independent review the same day: FatFS called from both cores
  would need a lock at FatFS level and break the reset escape hatch in two
  ways, and an open read handle makes core 1's own writes fail, some of them
  silently - so core 0 reads sectors of a leased file and never calls FatFS,
  and browsing moved back to menu time. Also from it: jobs run in a command
  of their own, not in any status read; the snapshot's source; a ring per
  core for the log; the tape deck's need for audio that survives a late main
  loop; several entries of the API table.
- 2026-12-30, step 0c: the draft is not moved out of the Unicard device; a
  job runs the device's own code inside IDLE, and the draft got an owner
  ("Jobs for core 1", "One editor at a time").
- 2026-12-30, step 0d: the password is set with the Receive page's code
  (no row of its own in Setup), the browser sends a hash of it also when it
  is set, and the old calls that only read stay open ("Security").

## What the reviews changed

The first version of this document was reviewed by an independent agent
against the code and by CodeRabbit (PR #86). Wrong in it, and corrected
above:

- "The menu, the explorer and Setup poll already": only the explorer does.
- The stolen slice was called "what a file command does": it freezes the Z80
  in a memory cycle, cannot contain an SD write, must serve a transaction
  that arrived during it, and cannot share the reset flag as written.
- "Every Setup page from the same engine": WiFi, Clock, Exit and the test
  tone are Z80 code.
- Finding a choice's values by sending "next": that changes the card.
- "The same SET again": with the value `+`.
- "A job has the rights of a Unicard command": the draft and its file live in
  the command object.
- The one-editor lock: no path checks an owner today.
- The server cannot send a body over 11.7 KB or with a zero byte.
- `MEM_SIZE 4000` does not bound lwIP's memory here.
- The header rule did not cover DNS rebinding; the stored hash and a plain
  WiFi password could leave the card in a downloaded ini; old calls with GETs
  that change things.
