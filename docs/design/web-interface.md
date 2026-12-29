# Web interface (Pico W)

Status: **design, not built** (2026-12-29). Target: the release after v0.8.0,
in five steps with a test build after each.

The card gets one web application for configuration and operation: everything
Setup does, plus files, drives, the boot menu, firmware update and
diagnostics, from a browser on the same network. It grows out of what is there
already: the small HTTP server of `src/rest_api.cpp` and the file upload of
[receive-files.md](receive-files.md).

Decided (Martin, 2026-12-29):

1. Configuration in the browser shows **the Setup pages**, from the same
   engine ([settings-forms.md](settings-forms.md)); no second set of forms.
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
  compose every Setup page as rows (widget, flags, text, the ini key, the
  editor's start text, two help lines) and take every change. Changes go into
  a draft ([settings-forms.md](settings-forms.md)); SAVE writes `mzpico.ini`,
  the ini check runs before a restart.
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

A job runs with the same rights and the same stack as a Unicard command: it
is called from the same place and may use FatFS, the draft and the devices.

### Time for jobs

1. **When the Z80 talks to the Unicard ports** - every status read of the
   menu, the explorer and Setup (they poll already). Core 1 runs one slice
   under that access's EXWAIT, as file commands do. No new risk on the bus.
   This alone makes the web interface work whenever the MZ-800 sits in the
   menu, the explorer or Setup.

2. **A stolen slice, when the Z80 does not talk to the card** (BASIC, a game,
   a monitor prompt). Core 0 sets the flag the idle branch already tests
   (`soft_reset_pending`, as the Setup restart does: no new test in the
   loop). In that branch core 1 **asserts EXWAIT itself**, runs one slice,
   releases EXWAIT and goes back to the loop. The Z80 freezes on its next
   machine cycle for the length of the slice - what a file command does to
   it, but at a moment it did not choose.

   What this costs the running program: a pause of a few milliseconds up to
   tens (an SD write), during which the DRAM is not refreshed and nothing is
   timed. Music stutters, a timing loop (tape, Quick Disk, a raster effect)
   can fail, and the slice must be bounded so that the DRAM keeps its
   content. Reads from the card's own state that need no storage are cheap;
   a file transfer is many slices.

   What has to be proven on hardware before anything is built on it:
   - a transaction in flight when EXWAIT comes is still served (the read SM
     waits for its verdict word, the write capture is complete in the FIFO);
   - the latency of the normal path does not change (the machine code of the
     loop outside the reset branch stays byte-identical);
   - the longest safe slice (DRAM), on a Frugal and both Deluxe layouts;
   - the reset escape hatch and a real Z80 reset arriving during a slice.

   Policy on top: a setting **Web while a program runs** (on by default if the
   hardware tests are clean), and a pacing rule - at most one slice per N ms -
   so a download cannot starve the program.

3. **Without core 1 at all**: what core 1 publishes as a snapshot (version,
   board, uptime, WiFi, heap and stack marks, what is mounted where, the
   unsaved-changes bits, "the MZ-800 is in the menu / is running a program")
   is answered by core 0 from the snapshot, at any time. The status page
   never waits.

If way 2 fails its hardware tests, the interface still works with ways 1 and
3: full function while the MZ-800 is in the menu, explorer or Setup, status
only while a program runs, and the page says so. That is the fallback, not
the plan.

**The first piece of work is therefore a spike**: the job channel with one
job (list a directory) and both ways of getting time, measured on hardware
with a program that detects stolen time (rdrtest for the bus, a tone for the
ear, a memory test for the DRAM).

## The page

One HTML file with its CSS and JavaScript inside, no framework, nothing
loaded from the internet, minified and gzipped at build time into a C array
(`scripts/gen_web_page.py`; the browser unpacks gzip, the card only sends
bytes). Budget: **30 KB gzipped**; the build fails above it. English only at
first; texts in one table so a second language is a table.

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
| `GET setup/pages`, `GET setup/page?name=`, `GET setup/field?page=&row=` | `form::pages`, `form::build` as JSON | job |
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

The old calls (`/api/status`, `/api/heap`, `/api/ramdisk...`, `/api/command`,
`/api/receive`, port 8080) stay for one release, behind the same security
checks, and are removed after it. The new server listens on **port 80**; 8080
keeps answering for that release.

### Setup in the browser

The page asks for the page list, then for a page's rows, and renders each
widget as a web control: `W_TOGGLE` a switch, `W_CHOICE` a select (values:
the engine is asked for the next value until it repeats - or the field
record gets the list, the cheaper change), `W_NUMBER`/`W_PORT`/`W_TEXT` an
input, `W_FILE` an input with the picker (`setup/dir`), `W_SLIDER` a range,
`W_ACTION` a button (with its question), `W_LINK` a link to the sub-page,
`W_ADD` an "Add" row. The two help lines of a field are shown under it.
`RES_MORE` ("the same SET again") is a loop in the page, as in the Z80
program. The `*` marks, Save, Discard and the check before a restart are the
engine's.

Texts are composed for 40 columns; the browser shows them as they are. The
row text is split at the label length the record carries (`num` of `W_INFO`)
where there is one.

**One editor at a time.** The draft is one. The snapshot says who holds it
(nobody / the MZ-800 / the web session). While Setup is open on the MZ-800
the browser shows the pages read-only with "Setup is open on the MZ-800";
while the browser holds the draft, `PAGES` from the Z80 answers the same way
round. A web draft is dropped when its session ends (logout, 10 min without a
call), a Z80 reset drops it as today.

## Security

Plain HTTP on the home network. What can be had, and is:

- **Other websites cannot call the card.** Every `/api` call must carry the
  header `X-MZPico: 1` (a page of another origin cannot send it without a
  preflight, which the card never answers), an `Origin` header, if present,
  must name the card itself, and no CORS header is ever sent. This also
  blunts DNS rebinding.
- **A password, mandatory.** Until one is set, the API answers only
  `status` (reduced) and the pairing calls. Setting the first password needs
  **a code shown on the MZ-800** (a new row on Setup's WiFi page, or the
  Receive code's mechanism): whoever sets it has to stand at the machine.
  Forgotten password: cleared from Setup on the MZ-800.
- **The password does not travel.** Stored as a salted SHA-256 (the hash is
  in the firmware for the update's signature), scrambled like the WiFi
  password (`wifi_secret.cpp`). Login is challenge and response:
  `session:hello` gives a nonce, `session:login` sends
  SHA-256(SHA-256(salt, password), nonce); the answer is a random session
  token, sent on every call in `X-MZPico-Token`. Two sessions at most, 10
  minutes of silence end one. Setting a password sends it once, over the
  local network, in the clear - said on the page.
- **The WiFi password is never sent out**, as in Setup.
- **Not protected**: someone listening on the network sees everything, and
  can replay a token while the session lives. The page and the docs say so.

Open point: whether a failed-login delay is worth its code (a LAN attacker
can try passwords at network speed; a 1 s delay after a failure costs
nothing).

## The name

`mzpico.local` through lwIP's mDNS responder (needs `LWIP_IGMP`; cost to be
measured). A second card on the network: `mzpico-<last 4 of the Pico ID>`
as a setting. Setup's WiFi page shows the address to type.

## Memory

- Flash: page 30 KB + card side about 20-30 KB (JSON for the forms, jobs,
  session, file manager glue, mDNS). Target under 60 KB for steps 0-3.
- RAM: no buffer per feature. One request head per connection (2 KB, three
  connections), one shared answer buffer of 4 KB that jobs fill in slices,
  Receive's ring (taken from the heap while a file moves, 4-16 KB), the
  snapshot (< 512 B), two sessions (< 100 B). JSON is written by a small
  streaming writer into the answer buffer; nothing builds a document in the
  heap.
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
| 0a | the spike: job channel, both ways of getting time, one job | stolen slices are safe, or the fallback is chosen |
| 0b | security (header, origin, pairing code, password, sessions), old calls behind it | nothing answers without a session |
| 0c | page pipeline, port 80, `mzpico.local`, snapshot, Status section | the page loads, status is live while a game runs |
| 1 | Setup in the browser, ini download/upload/check, restart, one editor at a time | every Setup page works from the browser |
| 2 | Files, Drives, Boot menu | file manager and mounts |
| 3 | Update, Log, the ini-error banner | update from the browser |
| 4 | Run on the MZ-800, live screen (investigation), API document | |

Every step: host tests in `tests/` (the forms as JSON against the same
expectations as `tests/unicard_sim`, the session and header rules, the job
protocol under a two-thread stress as `tests/receive` does), an independent
review of each pull request, and a hardware test build.

## Risks

1. **Stolen slices** (above). The whole "while a program runs" promise
   depends on it.
2. **RAM on Deluxe W** with the default devices: the answer buffer and the
   ring come on top of the 5.1 KB the packed images took.
3. **Core 0 stack** (#46): more code under the lwIP callbacks. Requests are
   parsed in the callback as today and answered from the main loop.
4. **Two editors** of one draft: the lock must survive a browser that
   disappears and a Z80 reset.
5. **Page size**: 30 KB is tight for seven sections; the file manager and the
   forms are the big parts.
