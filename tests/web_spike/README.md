# Web-job spike (issue #87)

A diagnostic firmware (`-DWEB_SPIKE=ON`, Pico W only) that lets a browser or
`spike.sh` make core 1 run a test job in three ways, to find out which of
them the web interface can use while a program runs
(`docs/design/web-interface.md`, "Time for jobs"). **Not for normal use**:
anyone on the network can hold the Z80 through `/api/spike`.

| Way | When the job runs | Needs |
|-----|-------------------|-------|
| `b` | inside a Unicard status read | the explorer (it polls the card) |
| `c` | inside the next read of any card port served under EXWAIT | a program that reads the card: a floppy or QD load, the explorer |
| `d` | at once: the card holds the Z80 by itself | nothing - this is the risky one |

Jobs: `spin` waits `us` microseconds and does nothing else; `list` reads the
root directory of sd:/ (a real SD read, its time is reported).

Counters (`GET /api/spike`): `done`, `timeouts` (nobody came by within 3 s:
ways b and c while the Z80 does not touch the card), `last_us`/`max_us`/
`avg_us` (the length of a slice), `entries`, `pending` (way d: what the Z80
was caught doing when the slice ended - `none` = a memory cycle).

`refused`: a request that came while a series ran (stop one with
`spike.sh <ip> x spin`). `fres` not 0 after a `list`: the read failed (no
card?) and `max_us` means nothing.

## Read this first

- **Way d can lose a read.** The card asserts /WAIT a little later than the
  normal path does. A read of a card port that started in that instant gets
  an undriven bus, and the card cannot tell: it counts it under
  `pending.read` like a clean one. Only step 5 (rdrtest) shows it, as a wrong
  byte, and the chance per slice is tiny - a clean result needs tens of
  thousands of slices, not hundreds.
- **memtest is optimistic.** It covers 44 of 64 KB. Take a margin of 2-4 on
  the first length that fails.
- **A reset is handled after the running slice.** Keep slices at 20 ms or
  less in step 8; with longer ones a failed reset says nothing about way d.
- **Never press RESET twice during `op=list`.** The double press makes the
  card flush and reboot while the other core may be reading the SD card.
  Step 8 uses `spin`.

## What to run

`tests/make_memtest_mzf.py` makes `memtest.mzf`: no I/O, checks 44 KB of RAM
for ever, prints the count of wrong bytes after every pass. `0000` must stay.

1. **Does way d work at all?** Start `memtest`, then
   `spike.sh <ip> d spin 1000 100 50` (100 slices of 1 ms). Expect `done`
   100, `pending.none` 100, and `0000` on the MZ-800.
2. **How long may the Z80 be held?** With `memtest` running, raise `us`:
   2000, 5000, 10000, 20000, 50000, 100000, 200000, each with `n` 100 and
   `gap` 50. Note the first length at which the count leaves `0000`. Repeat
   once with the machine warm (on for half an hour).
3. **A real SD read as a stolen slice**: `spike.sh <ip> d list 0 100 50`.
   `max_us` is how long the Z80 was held.
4. **What is heard**: a tune in BASIC (or a game with music), then step 1 and
   step 3 again. Is it audible at 1 ms? at a `list`?
5. **Bus under way d**: on a Deluxe with a `[ramdisk]`, run `rdrtest`, and
   during it `spike.sh <ip> d spin 200 50000 2` (50,000 short slices; repeat
   while rdrtest runs its passes). Its error count must stay 0;
   `pending.read` and `pending.write` show transactions caught by slices.
6. **Way c**: in the explorer (it polls), `spike.sh <ip> c list 0 50 100`:
   `done` 50, `c_port` the port that took it. Then during a floppy or Quick
   Disk load of a big program: does it load correctly, how much slower?
7. **Way b**: in the explorer, `spike.sh <ip> b list 0 50 100`: `done` 50;
   keys still feel right. In the menu: `timeouts` 1 (it does not poll yet).
8. **Reset**: with `spike.sh <ip> d spin 20000 1000 5` running, press RESET
   once: the menu comes back, no reboot of the card (WiFi stays). Then RESET
   twice quickly: the card reboots, as it always did.
