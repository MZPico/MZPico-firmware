# Receiving files over WiFi

Files from a PC's browser onto `sd:/` or `flash:/` while the card is in the
MZ-800 (issue #66, Pico W). For users:
[Setup → Receive](../settings.md#receive).

| Part | File |
|------|------|
| The Setup page | `src/setup_page_receive.*`, `src/mz_devices/unicard_receive.cpp` |
| The hand-over between the cores, and the files | `src/receive.*`, `src/piece_file.*` |
| The HTTP requests (core 0) | `src/rest_api.cpp` |
| The web page | `src/rest_page.inc` (one string constant in the flash) |

## Who writes when

Only core 1 touches the storage, and it has time for that only while the
Z80 waits for it. A file can therefore not be taken whenever a PC sends one:
the MZ-800 has to ask. The page's **Start** row answers `RES_MORE`
([settings-forms.md](settings-forms.md)), so Setup sends the same SET again
and again, and each one is one `rx::poll()`: at most one write of 8 KB, the
Z80 held by EXWAIT as in every file command. No page, no polls, and core 0
answers "not receiving" at once (`is_open()`: the last poll is at most 15 s
old).

This is also the protection: nobody on the network can put a file on the card
unless someone at the MZ-800 has asked for files, and shows a code.

## The hand-over

A ring buffer of 16 KB (8 or 4 if the heap has no more; 4 KB are always left
to lwIP). Core 0 fills it, core 1 empties it in whole sectors. While it is
full, core 0 keeps the received packets and does not acknowledge them
(`tcp_recved` only for bytes the ring took), so the TCP window closes and the
browser waits. Nothing is lost and nothing grows.

One file at a time. Every field has one writer, and the order is kept by
atomics:

| Core 0 | Core 1 |
|--------|--------|
| `ask()`: name, size, then a new `request` number | sees a number that is not `finished`, checks the name, makes the file |
| `answer()` | `answer`, then `answered` = that number |
| `put()`: bytes, then `head` | writes them, then `tail` |
| `give_up()`: `dropped` = the number (connection lost, 30 s of silence) | deletes the unfinished file |
| `result()` | `result`, then `finished` = the number |

Core 1 can end it at any time (ESC, Setup left, a Z80 reset) and never waits
for core 0: `session` = 0, and the ring is freed once core 0 has confirmed
it (`seen`), at the latest by the next start.

## The file

- It goes into `mzpico-receive.tmp` in the root of the same volume, with room
  for all of it in advance (so "full" is said before the first byte), and
  gets its name at the end. A Z80 reset leaves the temporary file; the next
  transfer overwrites it.
- The name is checked on the card: ASCII without `" * / : < > ? \ |`, no
  leading or trailing space, no trailing dot, 59 characters, and with the
  folder at most 63, which is what the file picker and the ini rows can hold.
- An existing file is replaced only with `replace=1`; never when it is open,
  read-only or a folder, when the folder is mounted as a disk (its contents
  are part of that disk), or when it is the `mzpico.ini` that Setup's unsaved
  changes will be written to.

## The requests

| Request | |
|---------|--|
| `GET /` | the web page |
| `POST /api/receive?name=N&size=S[&replace=1]` | would the card take it? The page asks first: a browser that has begun to send a large body does not always read an early refusal |
| `PUT /api/receive?name=N[&replace=1]` | the file as the body, with `Content-Length` |

The code is in the header `X-Code`. A page of another site cannot send that
header without asking the card first (CORS), and the card does not allow it.
Ten wrong codes stop the receiving.

The answer is JSON, `{"result":"ok","text":"Stored"}`; the results are listed
in `up_respond()`. After a refusal the rest of the body is read and thrown
away for up to 20 s: a connection closed with unread data is reset, and the
browser would show an error instead of the reason.

Connections that send nothing are closed after 10 s. Browsers keep some in
reserve, and lwIP has five.

## Tests

`tests/receive/run.sh` runs `rest_api.cpp` and `receive.cpp` with two threads
for the cores, FatFS on a volume in memory and lwIP's TCP interface on real
sockets (`lwip.cpp`: the window, the five connections and the reset on
unread data behave as in lwIP). It runs once with the address sanitizer and
once with the thread sanitizer. The Setup side is in
`tests/unicard_sim/draft.cpp`. Speed and behaviour on a real Pico W need the
hardware.
