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
3. All of steps 0-4 below go into the next release.
4. The page lives **in the firmware only** (no override from the SD card).
5. (2026-12-30) **The card holds the Z80 by /WAIT only while a device is
   handling a request the Z80 made, never on its own.**
6. (2026-12-30) What must work while a program runs is done **by core 0**:
   status, the tape deck, reading files. Everything else waits for the
   MZ-800 to be in the menu, the explorer or Setup.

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
| owns | the web server, sessions, the status snapshot, the log, **the tape deck** (an audio source: audio runs on core 0), and **a read-only way to files** (new: "Core 0 reads files") | the ini and its draft, Setup's engine, the mounts, every write to storage, the firmware update |
| works | always | while the Z80 is in a port access of the card |
| so the browser can | at any time, also while a program runs | only while the MZ-800 is in the menu, the explorer or Setup (they poll the card) |

For the user:

| Always | Only with the MZ-800 in the menu, explorer or Setup |
|--------|------------------------------------------------------|
| status | all Setup pages, save, discard, restart |
| the tape deck: play, pause, rewind, pick a block | upload, delete, rename, new folder |
| browse folders, download files (sd:/ first) | mount and eject images, the boot menu |
| the log | the firmware update |

The page shows which half is there: the snapshot says "the MZ-800 is in the
menu / is running a program", and the right half's controls are greyed with
that reason instead of failing.

### Jobs for core 1

A request of the right half becomes a **job** for core 1. One job at a time.
Core 0 writes the request (an operation code and its arguments, at most a few
hundred bytes) and publishes a request number; core 1 writes the answer into
a shared buffer and publishes "answered" (one writer per field, numbers
instead of locks, core 1 never waits for core 0 - as in
[receive-files.md](receive-files.md)). Long answers and file bodies go in
**slices**: one storage operation, at most 8 KB, and the job keeps a cursor.

**Core 1 runs a slice inside a status read of the Unicard ports**, at a
command boundary (no stream running, no parameter half sent, no answer
undelivered), under that read's EXWAIT - as file commands do. Today only the
**explorer** reads the status while it idles (the WiFi icon, about 8 times a
second). The menu and Setup sit in the keyboard scan, so they get an **idle
poll** (`external/manager`: one status read every so many keyboard scans,
20-50 a second). A slice that writes to the SD card can take tens of
milliseconds; the keyboard scan must not lose a short key tap to it.

Work riding on accesses to *other* devices (a floppy read of a game that
asks for the next disk) fits the rule but stretches a transfer the program
times itself; it is **not planned**. A disk swap from the browser waits for
the menu or explorer, like the rest of the right half.

What a job may touch - it is not "a Unicard command from another door":

- the draft and the reading of the ini move **out of the command object**
  into a module both the Unicard commands and the jobs use, with the lock of
  "Setup in the browser" below in it;
- jobs get their **own** file object, directory object and buffers (members
  of the job module, not locals: the 4 KB stack), never the command's
  `buf_`, `rec_`, stream or status bytes.

What the protocol needs beyond Receive's:

- a **request number from the browser** on every changing call, so that a
  repeated POST is answered from the last result and not done twice;
- **cancel**: a browser that disappears mid-upload leaves a job with an open
  file. Core 0 marks it dropped (connection lost, 30 s of silence); core 1
  closes the file at its next slice. A Z80 reset cancels the job;
- Receive's one-way ring becomes the job module's file buffer, and Receive's
  page a user of it.

### Core 0 reads files

New, and a piece of work of its own (design, independent review and host
tests before anything depends on it). Today the storage is **single-context
by design**: FatFS is built without re-entrancy, the SD driver and
`flash_fs.c` assume one caller, and that rule is what protects the data.

What is wanted: core 0 can open a file or a directory **read-only**, read it
in small pieces, and close it - for the tape deck (about 150 bytes a second),
for browsing and for downloads - while core 1 keeps serving the bus.

The shape, to be worked out:

- **One lock around the storage**, taken by core 0 for one short operation at
  a time (a directory entry, a block of a file) and by core 1 for each of its
  operations. When core 1 finds it taken it waits - inside a port access,
  with the Z80 already held: the rule is kept, a file access now and then
  takes a few milliseconds longer. Core 0 never holds it across network I/O.
- **sd:/ first.** flash:/ is harder: core 1 erases and rewrites its sectors
  and its map, and a flash operation stops the other core
  ([CLAUDE.md](../../CLAUDE.md), "Flash filesystem"). Until that is designed,
  flash:/ is browsed through jobs only.
- **What core 0 may see changing under it**: a file core 1 is writing, a
  folder mounted as a floppy with unsaved staging, an image being formatted.
  Read-only handles and FatFS's own file lock give "busy", not garbage -
  to be shown per case, not assumed.
- **Core 0's stack** is nearly full ([core-stacks.md](core-stacks.md), #46)
  and FatFS with the SD driver needs about 1.4 KB: the reading runs on a
  stack of its own (a static block, entered like
  `core_stack_call_borrowed`), from the main loop, never from an lwIP
  callback.
- **The reset escape hatch** flushes from an interrupt on core 0: it must
  not run into core 0's own half-done read.

If its review finds the risk too high, the fallback is: the tape deck loads a
whole tape into RAM when it is inserted (a limit on its size), and files are
browsed only while the MZ-800 polls. The split above then shrinks on its
left side; nothing else changes.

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
| `POST session:hello`, `session:login`, `session:pair`, `session:password` | see Security | core 0 |
| `GET setup/pages`, `GET setup/page?name=`, `GET setup/choices?page=&row=` | `form::pages`, `form::build` with every row's whole field, a row's values (read-only) | job |
| `GET wifi/scan`, `POST wifi:join`, `POST clock:set`, `POST sound:test` | the special pages: what WIFISCAN, WIFISET, the clock commands and AUDIOSET do | job |
| `POST setup:set`, `setup:save`, `setup:discard` | `form::plan`, SAVE, DISCARD | job |
| `GET setup/dir?...` | the file picker's window | job |
| `GET config/ini`, `PUT config/ini`, `POST config:check` | download, upload (to the draft, checked), the ini check | job |
| `POST card:restart` | as Setup's restart | job |
| `GET files?path=`, `GET file?path=` | browse and download: sd:/ at any time, flash:/ through a job | core 0 (sd:/), job (flash:/) |
| `PUT file?path=`, `POST files:mkdir`, `:rename`, `:delete` | the rest of the file manager | job, sliced |
| `GET tape`, `POST tape:insert`, `:play`, `:pause`, `:rewind`, `:seek` | the tape deck (Deluxe; see Tape deck) | core 0 |
| `GET drives`, `POST drives:mount`, `:eject` | floppy 1-4 and Quick Disk, as FDDMOUNT | job |
| `GET menu`, `POST menu:...` | the boot menu, through the Menu page of Setup | job |
| `GET update`, `POST update:check`, `:install`, `PUT update/file` | the signed update of [firmware-update.md](firmware-update.md); no second path to the flash | job, sliced |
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

**The generic pages** come from the engine. One job, `setup/page`, runs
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

**One editor at a time.** The draft is one, and today nothing guards it:
PAGES drops any open draft, SETCONFIG, the boot-menu move and WIFISET write
into whatever draft is open (the explorer's "add to boot menu" would land in
the browser's), a Z80 reset and RESET drop it, and Receive and Update work
only while Setup polls. The lock goes into the draft module:

- the draft has an owner (nobody / the MZ-800 / web session n); every path
  above checks it and answers "Setup is open in a browser" or "Setup is open
  on the MZ-800";
- the other side sees the pages **read-only**;
- a web draft ends when its session ends: logout, or **10 minutes without a
  changing call** (the status poll does not count - a forgotten tab must not
  hold the draft). Dropping a draft takes back what it changed in the
  running card (drives, WiFi) and needs core-1 time; while a program runs
  the drop waits for the next poll and the snapshot says "ending";
- a Z80 reset drops it as today, and the page is told;
- Receive and the upload of an update file get a driver that does not depend
  on a Setup page being polled (the job channel).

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
- **A password, mandatory.** Until one is set, the API answers only a
  reduced `status` and the pairing calls. Setting the first password needs
  **a code shown on the MZ-800** (Setup; the WiFi page is Z80 code, so the
  row goes on a generic page - Card or a new "Web" page): whoever sets it has
  to stand at the machine. Forgotten password: cleared from Setup.
- **The password does not travel at login.** `session:hello` gives the salt
  and a nonce (from `pico_rand`, one use, 60 s); `session:login` sends
  SHA-256(SHA-256(salt, password), nonce); the answer is a random session
  token, sent on every call in `X-MZPico-Token`. Two sessions; a third login
  ends the one idle longest. Setting a password sends it once in the clear,
  said on the page. The browser needs its own SHA-256 in the page (about
  1 KB): `crypto.subtle` does not exist on a plain-http page.
- **What is stored is as good as the password** (who has the stored hash can
  log in). It is kept scrambled like the WiFi password and **never leaves
  the card**: `config/ini` and the file manager give `mzpico.ini` with the
  WiFi password - also a plain `wifi_password` of a hand-edited ini - and
  the web password's line blanked, and an uploaded ini keeps the stored ones
  when its own are blank.
- **Not protected**: someone listening on the network sees everything, can
  replay a token while the session lives, and can try passwords offline
  against a recorded login (plain SHA-256 is fast; a slow derivation is not
  affordable on this processor). The page and the docs say so. A 1 s delay
  after a failed login stops guessing through the card.

SHA-256 on the card runs once per login, in the main loop of core 0, not in
an lwIP callback (stack: [core-stacks.md](core-stacks.md)).

## The name

`mzpico.local` through lwIP's mDNS responder. It needs `LWIP_IGMP`, one more
UDP control block (4 by default; DHCP, DNS and SNTP use them) and timers
(`MEMP_NUM_SYS_TIMEOUT` is set by hand to the internal count + 1): the pools
have to be sized for it, and its cost measured, before it is promised. A second card on the network: `mzpico-<last 4 of the Pico ID>`
as a setting. Setup's WiFi page shows the address to type.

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
- Stack: job code runs on core 1 under the budget of a Unicard command
  (check with `scripts/stack_depth` per job); core 0's request path must not
  get deeper than `rest_parse_and_handle` is today (its `sscanf` goes: #74).

## Log

`printf` goes nowhere in MZ-800 mode today. A 2 KB ring (core 1 and core 0
write, core 0 reads) keeps the last lines; `GET log` gives them. Boot
messages ("device skipped: no memory", ini errors) become visible for the
first time. The page shows a red banner while the ini check of the last boot
had errors.

## Tape deck (Deluxe)

The card's audio output, plugged into the MZ-800's READ jack, plays tape
signals: the way to load **multi-part tape games** and anything with its own
loader, since the card cannot intercept the ROM's tape routines. A feature of
its own (its issue has the details); what it asks of this design:

- it is an audio source on core 0 and is controlled from the browser at any
  time - while the game sits in its tape loop and never touches the card;
- it reads its file through "Core 0 reads files" (a tape is read at about
  150 bytes a second), or, in the fallback, from RAM;
- **control is manual**, as with a real recorder on that jack: the MZ-800
  cannot start or stop it (with the jack in use the sense line reads
  "running" - Martin - so the ROM never switches the motor and never waits
  for PLAY). Baseline: the tape keeps running, block after block with a
  pause between, and the page has play, pause, rewind and the block list.
- Formats: MZF (one block) and MZT (several). The standard Sharp pulses
  (about 240 and 460 microseconds) are rendered by the sound engine's
  sub-sample edges; speed and polarity are settings.
- The output is shared with the sound chips: tape on one stereo channel,
  sound on the other, or the cable is moved.

Not known yet, to be found on hardware before it is promised: the level and
polarity the READ input needs; whether the ROM's read loop can be recognised
from the memory writes a Deluxe sees (the keyboard strobe it writes while it
checks BREAK - from memory of the ROM, unverified), for an automatic start.

Saving to tape is not possible: the card has no audio input.

## Extras (step 4)

- **Run on the MZ-800**: drop an MZF (or pick a file on the card) in the
  browser and the MZ-800 starts it - when it sits in the menu or the
  explorer, which ask the card "anything to start?" in the poll they do
  already. Needs a small change in `external/manager`. While a program runs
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
| 0b | core 0 reads files (sd:/): design, independent review, host tests under two threads, then the code | downloads and browsing while a program runs, no bus errors (rdrtest), no file damage |
| 0c | the draft and ini access out of the command object, with the owner lock; own file objects for jobs; the job protocol; idle polls in the menu and Setup (`external/manager`) | Setup on the MZ-800 unchanged; jobs run while the menu idles |
| 0d | the server: streaming sender, three connections, port 80; security (header, Host, pairing code, password, sessions); the old calls behind it | nothing answers without a session; a 30 KB page loads |
| 0e | page pipeline, snapshot, Status section, `mzpico.local` if its cost is acceptable | status is live while a game runs |
| 1 | the generic Setup pages (with the read-only choice list), the WiFi, Clock and Exit pages and the test tone in the browser, ini download/upload/check, restart, one editor at a time | Setup complete from the browser |
| 2 | Files (browse and download at any time; the rest through jobs), Drives, Boot menu | file manager and mounts |
| 3 | Update, Log, the ini-error banner | update from the browser |
| 4 | Run on the MZ-800, live screen (investigation), API document | |
| 5 | Tape deck (Deluxe): after its hardware check of level and polarity | a multi-part tape game loads |

Every step: host tests in `tests/` (the forms as JSON against the same
expectations as `tests/unicard_sim`, the session and header rules, the job
protocol under a two-thread stress as `tests/receive` does), an independent
review of each pull request, and a hardware test build.

## Risks

1. **Core 0 reads files**: it gives up "one core only" for the storage. A
   locking mistake damages files. It gets its own design, review and tests,
   and has a fallback.
2. **RAM on Deluxe W** with the default devices: the answer buffer and the
   ring come on top of the 5.1 KB the packed images took.
3. **Core 0 stack** (#46): more code under the lwIP callbacks. Requests are
   parsed in the callback as today and answered from the main loop.
4. **Two editors** of one draft: the lock must survive a browser that
   disappears and a Z80 reset.
5. **Page size**: 30 KB is tight for seven sections; the file manager and the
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
  moved the work that must be possible at any time to core 0 ("The split",
  "Core 0 reads files").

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
