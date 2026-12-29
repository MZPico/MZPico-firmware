# Web interface (Pico W)

Status: **design, not built** (2026-12-29; revised the same day after an
independent review and CodeRabbit - see "What the reviews changed" at the end).
Target: the release after v0.8.0, in steps with a test build after each.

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

## The constraint that shapes everything: who has time

Only core 1 touches the storage, the ini, the draft and the devices, and it
works **only while the Z80 waits for it**: inside a port access, with the Z80
held by EXWAIT. Between accesses core 1 spins in `listen_loop`, whose idle
branch must stay as short as it is (its length is the latency to the next
`set_exwait()`; one more tested flag has broken boot before). Core 0 serves
the network and must not touch any of core 1's state; FatFS is single-context
by design, and core 0 has no stack left for it.

Receive lives with this by having the MZ-800 ask: its Setup page polls, each
poll is one slice of work. That is right for uploads and wrong for a web
interface, which has to work when nobody sits at the MZ-800 - and, as far as
it can, while a program runs.

So every request that needs the card's state becomes a **job** for core 1,
and core 1 gets time for jobs in two ways.

### Jobs

One job at a time. Core 0 writes the request (an operation code and its
arguments, at most a few hundred bytes) and publishes a request number;
core 1 writes the answer into a shared buffer and publishes "answered". The
protocol is the one of Receive (one writer per field, numbers instead of
locks, core 1 never waits for core 0) and Receive's ring is reused for the
bytes of a file in either direction. Long answers (a directory, a file being
downloaded) are produced in **slices**: core 1 fills the buffer, core 0 sends
it, core 1 continues - the job keeps a cursor. A slice is bounded like
Receive's: one storage operation, at most 8 KB.

A job runs on core 1 with a Unicard command's stack budget, but not with its
state: see "What a job may touch".

### Time for jobs

Listed from safe to risky. The first piece of work is **a spike that
measures them on hardware**; what the interface can promise while a program
runs is decided by its result, not by this document.

**A. Without core 1** - what core 1 publishes as a snapshot (version, board,
uptime, WiFi, heap and stack marks, what is mounted where, the
unsaved-changes bits, who holds the draft, "the MZ-800 is in the menu / is
running a program") core 0 answers from the snapshot at any time. The status
section never waits.

**B. When the Z80 talks to the Unicard ports.** Core 1 runs one slice under
that access's EXWAIT, as file commands do, at a command boundary (no stream
running, no parameter half sent, no answer undelivered). No new risk on the
bus. But today only the **explorer** polls the card while it idles (the WiFi
icon, about 8 times a second); the menu and Setup sit in the keyboard scan
and touch the card only on a key press. So this needs an **idle poll in the
menu and in Setup** (`external/manager`: one status read every so many
keyboard scans, 20-50 a second), and slices short enough not to disturb the
key scan: a slice that writes to the SD card can take tens of milliseconds
(a card's busy time can reach 250 ms), a short key tap could be lost then.
Reads are short.

**C. When the Z80 talks to any port of the card that is served under EXWAIT**
(the floppy controller above all: a game waiting for "insert disk 2" polls
it). The idea: while a job waits, the flat dispatch entries of those ports
point at a thunk that runs one slice and then the real handler - no new test
in `listen_loop`, the table is read as before. *Not verified*: who may
rewrite the entries (they belong to core 1; core 0 would write single words),
and what a slice does to a floppy or Quick Disk transfer that is timed by the
program. To be judged in the spike. It is what would make "swap the disk
from the browser while the game asks for it" work without way D.

**D. A stolen slice, when the Z80 does not talk to the card at all.** Core 1
asserts EXWAIT itself, runs one slice, releases. This is the risky one, and
the review of this document found it harder than first written:

- The Z80 is most likely frozen **in a memory cycle**, not in an I/O cycle
  as with a file command. /WAIT is honoured in every machine cycle, so the
  DRAM is not refreshed for the length of the slice. The firmware has
  refused exactly this before (`bus.hpp`, the note on `boot_create_exwait`).
  4164-class DRAM is specified for 2-4 ms; real retention is far longer at
  room temperature and halves about every 10 degrees. An estimate, to be
  measured warm: **10-20 ms at most**. An SD write cannot be bounded to
  that, so a stolen slice may only read (and only what is short) or work in
  RAM. No uploads, no saves this way.
- A real floppy or Quick Disk interface on the same bus, mid-transfer, loses
  bytes when the Z80 is frozen; a write corrupts the disk. The card cannot
  see that from its side.
- **A transaction that arrived during the slice must be served before EXWAIT
  is released**, by a copy of the dispatch inside the slice's branch:
  after the release the Z80 samples /WAIT within a clock and the hot path
  would not re-assert it in time, and for a port without EXWAIT not at all.
- **It cannot simply ride on `soft_reset_pending`.** The reset handler
  treats "flag already set" as a wedged core 1 and takes the escape hatch
  (a flush in the IRQ on core 0 while core 1 is inside FatFS, then a
  reboot); the branch runs `softResetAll` and `restart_bus_sms`; it stamps
  `last_soft_reset_ms`, which arms the "second press within 3 s" reboot; and
  its last line would erase a job posted during a reset. A job needs its own
  flag *tested inside the branch* (as `restart_requested` is), the handler
  must tell the two apart, and a reset that arrives during a slice must
  stay pending. Whether that still adds nothing to the hot path is a
  question for the disassembly, not for the source.

If D is not clean on a Frugal and both Deluxe layouts it is left out, and C
is judged on its own. **The floor** is A + B: full function while the MZ-800
is in the menu, the explorer or Setup, status only while a program runs, and
the page says "the MZ-800 is running a program". A setting **Web while a
program runs** (off / disk swaps only / on) exposes whatever C and D turn
out to allow.

### What a job may touch

A job is not "a Unicard command from another door". Before any job exists:

- the draft and the reading of the ini move **out of the command object**
  into a module both the Unicard commands and the jobs use, with the lock of
  "Setup in the browser" below in it;
- jobs get their **own** file object, directory object and buffers (members
  of the job module, not locals: the 4 KB stack), and never the command's
  `buf_`, `rec_`, stream or status bytes;
- a job never runs between two polls of a running stream or while an answer
  of a command waits to be read.

### What the protocol needs beyond Receive's

- A **request number from the browser** on every changing call, so that a
  repeated POST (a retry after a lost answer) is answered from the last
  result and not done twice ("next value" twice).
- **Cancel**: a browser that disappears mid-download leaves a job with an
  open file. Core 0 marks it dropped (connection lost, 30 s of silence);
  core 1 closes the file when it next has time; until then the one job slot
  is taken and the file is locked against the Z80. A Z80 reset cancels the
  job and its cursor.
- Receive's ring carries bytes from core 0 to core 1 only and belongs to
  Setup's page (its code, its 15 s beat, 63-character paths). A download
  needs the mirrored ring; both become one two-way buffer of the job module,
  and Receive's page becomes a user of it.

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

Sections: Status, Setup, Files, Drives, Boot menu, Update, Log.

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
| `GET files?path=`, `GET file?path=`, `PUT file?path=`, `POST files:mkdir`, `:rename`, `:delete` | the file manager; sd:/ and flash:/ | job, sliced |
| `GET drives`, `POST drives:mount`, `:eject` | floppy 1-4 and Quick Disk, as FDDMOUNT | job |
| `GET menu`, `POST menu:...` | the boot menu, through the Menu page of Setup | job |
| `GET update`, `POST update:check`, `:install`, `PUT update/file` | the signed update of [firmware-update.md](firmware-update.md); no second path to the flash | job, sliced |
| `GET log?since=` | the boot and run log (see Log) | core 0 |
| `POST run?path=`, `PUT run` | start a program on the MZ-800 (see Extras) | job + the Z80 |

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
  the drop waits and the snapshot says "ending";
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
| 0a | the spike: a job channel with one read-only job; ways B, C and D measured (rdrtest for the bus, a tone for the ear, a memory test for the DRAM, a floppy transfer) | which of C and D exist; the floor otherwise |
| 0b | the draft and ini access out of the command object, with the owner lock; own file objects for jobs; idle polls in the menu and Setup (`external/manager`) | Setup on the MZ-800 unchanged; jobs run while the menu idles |
| 0c | the server: streaming sender, three connections, port 80; security (header, Host, pairing code, password, sessions); the old calls behind it | nothing answers without a session; a 30 KB page loads |
| 0d | page pipeline, snapshot, Status section, `mzpico.local` if its cost is acceptable | status is live while a game runs |
| 1 | the generic Setup pages (with the read-only choice list), the WiFi, Clock and Exit pages and the test tone in the browser, ini download/upload/check, restart, one editor at a time | Setup complete from the browser |
| 2 | Files, Drives, Boot menu | file manager and mounts |
| 3 | Update, Log, the ini-error banner | update from the browser |
| 4 | Run on the MZ-800, live screen (investigation), API document | |

Every step: host tests in `tests/` (the forms as JSON against the same
expectations as `tests/unicard_sim`, the session and header rules, the job
protocol under a two-thread stress as `tests/receive` does), an independent
review of each pull request, and a hardware test build.

## Risks

1. **Time while a program runs** (ways C and D above). Both are unproven;
   the floor without them is "menu, explorer and Setup only".
2. **RAM on Deluxe W** with the default devices: the answer buffer and the
   ring come on top of the 5.1 KB the packed images took.
3. **Core 0 stack** (#46): more code under the lwIP callbacks. Requests are
   parsed in the callback as today and answered from the main loop.
4. **Two editors** of one draft: the lock must survive a browser that
   disappears and a Z80 reset.
5. **Page size**: 30 KB is tight for seven sections; the file manager and the
   forms are the big parts.
6. **The refactoring of step 0b** touches the draft and the Unicard device,
   the best-tested code of the card; `tests/unicard_sim` has to hold
   unchanged through it.
7. **Four screens twice** (WiFi, Clock, Exit, the test tone): they can drift
   from the Z80 program.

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
