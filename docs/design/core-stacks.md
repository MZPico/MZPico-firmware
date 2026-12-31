# Core stacks

Where the two stacks are, how deep the firmware goes into them, how that is
measured, and the rule for new code. Written for issue #46; the numbers are
from the v0.8.0 tree with all the Settings pages, built with
arm-none-eabi-gcc 13.2.

## Layout

The RP2040 has two 4 KB "scratch" RAM banks above the 256 KB main RAM. The
pico-sdk linker script (`memmap_default.ld`) gives one to each core:

| Address | What |
|---------|------|
| `0x20000000` – `0x20040000` | main RAM: `.data`, `.bss`, then the heap up to `__HeapLimit` = `0x20040000` |
| `0x20040000` – `0x20041000` | SCRATCH_X: **core 1's stack**, top at `0x20041000` |
| `0x20041000` – `0x20042000` | SCRATCH_Y: **core 0's stack**, top at `0x20042000` |

Nothing else is placed in the scratch banks (`.scratch_x` and `.scratch_y`
are empty in every variant). So **each core has 4 KB**, not the 2 KB the
SDK's `PICO_STACK_SIZE` default (0x800) suggests: that number only sizes
the reservation in the linker script. The stacks start at the top of their
bank whatever it says - `multicore_launch_core1()` takes
`__StackOneBottom + sizeof(core1_stack)`, which is the end of SCRATCH_X for
any size. CMake sets `PICO_STACK_SIZE` and `PICO_CORE1_STACK_SIZE` to
`0x1000`, which changes no address at run time but makes the link fail if
anything is ever placed in a scratch bank, and makes `__StackBottom` /
`__StackOneBottom` the real low ends.

What an overflow hits, silently (there is no fault on the M0+):

- **core 1** below `0x20040000`: the top of the heap. Harmless while malloc
  has not handed that memory out, memory corruption once it has (a nearly
  full heap: W builds, a 128 KB RAM disk, cow).
- **core 0** below `0x20041000`: the top of core 1's stack, i.e.
  `listen_loop`'s frame and the frames of the handler that is running.

## Measuring on the card

`src/core_stack.c` paints both stacks with a pattern before core 1 is
launched (`core_stack_paint()`, core 0, ~8 KB of word stores). The
high-water mark is the lowest word that no longer holds the pattern; the
lowest four words are the overflow canary. When boot is over, core 1 notes
how deep boot went and paints its stack again below the current frame
(`core_stack_boot_done()`), so that the mark reported afterwards is what
the bus handlers used - boot alone goes ~1.9 KB deep (`iniparser_getstring`
has a 1 KB frame) and would hide them. A canary that boot killed stays
reported.

Reading it:

- **Pico W**: `GET /api/heap` (and `/api/status` under `"heap"`), object
  `"stack"`:
  `{"core0":{"size":4096,"used":N,"overflow":0},"core1":{"size":4096,"used":N,"boot":N,"overflow":0},"ini":{"size":12288,"used":N,"overflow":0,"denied":N},"paint_us":N,"ini_paint_us":N,"boot_done_us":N}`
  - `used` bytes (high-water mark), `boot` = core 1's boot phase, `ini` =
  the borrowed stack of the ini parse (below; `denied` = allocations refused
  to keep the heap out of it, 0 unless the ini is larger than the heap), the `_us` values = what the
  painting and scanning cost at boot, in microseconds.
- **every board**: `CARDINFO` (unicard 0x9D) bytes 62 (core 1, since the bus
  is served) and 63 (core 0): the mark in 16-byte units, `0xFF` = overflow.
  `tests/make_stktest_mzf.py` writes `stktest.mzf`; run from the explorer
  it prints the two bytes as four hex digits (`7C3A` = core 1 0x7C × 16 =
  1984 bytes, core 0 0x3A × 16 = 928 bytes).

The marks only grow until the card restarts: do the operation first, read
afterwards. Limits of a pattern: a frame whose low part is never written
(an unused buffer) is not seen, and neither is an overflow that jumps over
the canary without writing to it.

`tests/core_stack/run.sh` runs `core_stack.c` as Thumb-1 code on QEMU.

## Budget by call-graph arithmetic

`scripts/stack_depth/stack_depth.py ELF core1.py` sums the frames along the
deepest path from each root: frames from the prologues in the disassembly,
edges from `bl`/tail `b`, virtual calls resolved from the vtables in the
ELF, function pointers by the rules in the model file (`core1.py`,
`core0.py`); `--su` cross-checks the frames against GCC's `-fstack-usage`
(658 of 674 comparable functions agree, the rest are mostly `.part` clones
and thunks). It is a sum over the static graph, **not a measurement**: a path
may be impossible at run time, a missing rule would hide a callee
(`--unres` lists the candidates; none are left on core 1), interrupt
frames are not included. Recursion: no path holds a function twice, and the
deepest such path is searched exhaustively; where that is not feasible
(core 0's lwIP graph) the tool prints an upper bound and says so.

Core 1, bytes of 4096 (12 of them hold the SDK's launch words at the top),
the same in all five variants within 40 bytes - the larger figure is shown.
The SD driver's error report is included (`error_message_printf` +
`vsnprintf`, ~580 bytes at the bottom of every path that reaches the card):

| Path | v0.7.0 | v0.8.0 |
|------|-------:|-------:|
| under every handler: `device_main1` + `listen_loop` | 688 | 80 |
| boot: ini parse (`iniparser_load`, with its error report) | 9504 | 480 + 8896 on the borrowed stack |
| the same if nothing can be borrowed (heap within 12 KB of its end; not at boot) | - | 9272 |
| boot: FDC config with a folder mount | 4264 | 2840 |
| **boot: RAM disk, cow image (the deepest of boot)** | 4008 | **3016** |
| boot: pico_rd image | 3912 | 2944 |
| boot: Quick Disk config with a folder mount | 3616 | 2264 |
| boot: SRAM card config | - | 2240 |
| unicard FDDMOUNT, floppy, the old folder commits first | 4136 | 2392 |
| unicard FDDMOUNT, floppy, mount only | 3312 | 2152 |
| unicard FDDMOUNT, Quick Disk folder | 3728 | 2040 |
| unicard SETCONFIG / WIFISET (ini rewrite) | 2672 | 2112 / 2128 |
| unicard INI / COPY / OPEN / READDIR | 2568 / 2360 / 2264 / 2096 | 1984 / 1752 / 1656 / 1488 |
| unicard INICHECK (the check before a restart) | - | 1928 |
| Settings, FORM: **a Drives change made at once, the old folder commits first** | - | **2568** |
| Settings, FORM: a Drives change made at once, mount only | - | 2384 |
| Settings, FORM: SAVE / DISCARD (disks mounted again, the old folder commits) | - | 2128 / 2496 |
| Settings, FORM: Config, previous or default settings loaded | - | 2376 |
| Settings, FORM: page list, first opening (password scrambled, two ini rewrites; W) | - | 2184 |
| Settings, FORM: a change written (ini rewrite) / a line moved | - | 2184 / 2168 |
| Settings, FORM: deciding a change: RAM disks / power-on / SRAM card / built-in / Menu / Drives | - | 2040 / 1976 / 1912 / 1560 / 1136 / 936 |
| Settings, FORM: showing a page: RAM disks, SRAM card / built-in / Menu / Drives | - | 1936 / 1232 / 1120 / 960 |
| Settings, FORM: a window of the file picker | - | 1824 |
| FDC read port (refill, a folder's commit) | 4216 | 2160 |
| FDC write port (flush, a folder's commit) | 3696 | 2240 |
| Quick Disk read / write (rescan, save engine) | 3352 / 3328 | 2224 / 2200 |
| RAM disk / pico_rd / SRAM disk handlers | 1896 | 1288 |
| Z80 reset: `flushAll` / `softResetAll` / of it Settings' unsaved changes | 3544 / 4064 / - | 2088 / 2464 / 496 |
| Settings restart (`card_restart_now`) | 3552 | 2096 |
| **deepest after boot** | **4272** | **2628** |

So v0.7.0 was at or just over the 4 KB on the commit paths (and 4.7 KB over - 5.4 KB
when it reported a syntax error - during every boot's ini parse, into heap that is free at that moment);
v0.8.0 leaves **~1440 bytes** under the deepest handler path and ~1080
under the deepest boot path. Add ~64 bytes for the one interrupt core 1
takes (the flash lockout request of the other core). (The deepest-after-boot
row goes through the dispatch for shared ports, 60 bytes more than the
unicard's own rows.)

Core 0 (rough: the lwIP callback rules are wide and that graph has cycles, too
many for an exhaustive search - for the W thread there is the deepest path the
tool found and an upper bound, and the real maximum lies somewhere between;
the mark on the card is the better figure):

| Path | v0.7.0 | v0.8.0 |
|------|-------:|-------:|
| non-W thread (audio poll) | 336 – 608 | same |
| W thread: WiFi poll loop, lwIP, REST, cloud HTTP, relay | path found: 3472; upper bound: 7744 | same |
| W thread, since the web interface's step 0e: an mDNS packet of anybody on the network (`mdns_handle_response`, a 1096-byte frame) | - | 2088 (after v0.8.0) |
| W thread: a probe for our own name while we probe - a second card starting in the same 0.75 s (`mdns_handle_probe_tiebreaking`, 1544 bytes) | - | 3528 (after v0.8.0) |
| interrupt: reset escape hatch (`flushAll`); after v0.8.0 from the top of the stack, on top of nothing | 2868 | 2020 |
| interrupts: audio DMA, alarm pool, lockout, cyw43 | 12 – 48 | same |
| USB mode: `tud_task` → first mount of blank flash (`create_fatfs_disk`, a 1760-byte frame) | 3352 | same |
| USB mode: USB interrupt | 260 | same |

An interrupt row comes on top of a thread row (+32 bytes of exception
frame) - **but for the reset escape hatch** (after v0.8.0): its flush does
not run on top of the thread any more. The handler sets the stack pointer
to the top of core 0's stack and calls the flush from there
(`core_stack_core0_from_top`, `escape_hatch` in `device.cpp`); it ends in a
reboot, nothing of what was interrupted runs again, and so the flush has the
whole 4 KB for its 2.0 KB. Up to v0.8.0 the sum did not fit on a Pico W:
2020 + 32 (2028 on today's build) on top of a thread deep in a REST request or a cloud transfer
(paths of ~3500), and since the web interface's mDNS on top of any `.local`
packet of the network - measured on a card: a thread mark of 2160, so 4212
with the flush, 116 bytes below the stack into core 1's.

## What was done (issue #46)

- `device_main1` is two functions: `boot_devices()` (never inlined) and
  the call of `listen_loop`. Boot's frame no longer lies under the
  handlers.
- The ini parse runs on a **borrowed stack**: `iniparser_load_file` keeps
  five 1 KB line buffers (a 6224-byte frame; the submodule is not ours to
  change), ~8.2 KB in all. `core_stack_call_borrowed()` runs it on the 12 KB
  right below `__HeapLimit`. While it is in use the heap **ends below it**:
  `core_stack.c` owns `_sbrk` (the SDK's is weak; same behaviour otherwise)
  and lowers its limit, so neither the ini dictionary, which has no size
  limit, nor the other core can allocate into the parser's frames. Order:
  limit first, then the break is read - under the heap lock on W; on the
  other builds core 0 allocates nothing during boot. An allocation that
  does not fit returns NULL. iniparser does not report that (it returns
  the lines read so far as if they were all), so `ini_load_big_stack` looks
  at `core_stack_borrow_denied()` and treats such an ini as unreadable: the
  one in flash is used, and without one the boot halts as it does without
  any ini. No memory is allocated for the stack; the heap layout is
  untouched. If the break is already inside those 12 KB the call runs on
  the core stack as it always did, and the canary reports it.
- Directory scans keep their `DIR` + `FILINFO` (376 bytes) off the stack:
  in a member of the mount for floppy folders (`FDCDirSource::scan_`), in
  one static for Quick Disk folders. The difference is who scans: a floppy
  folder commits from `flush()`, which the reset escape hatch calls on
  core 0 while core 1 may be scanning for another drive; the Quick Disk
  scans run on core 1 only. The scans use the object's own `FIL` (`cur_`)
  instead of a local one.
- A `FILINFO` (or `FIL`) that is needed for one question lives in a small
  function of its own that is **never inlined**
  (`__attribute__((noinline))`): `path_is_dir`, `fd0disabled_cfg_exists`,
  `path_stat`, `image_needs_creating`, `image_missing_or_short`,
  `stat_size`. The frame exists while the question is asked instead of
  lying under everything the caller does next. No RAM cost.
- `flash_fs_verify_FAT_sector` compares against the XIP view in place (was
  a 512-byte copy at the bottom of every flash:/ write).
- `fprintf(stderr, ...)` is gone from `qd.cpp`: newlib formats an
  unbuffered stream through a 1 KB stack buffer (`__sbprintf`).

RAM: +400 to +424 bytes of `.bss` (the Quick Disk scan scratch, the
bookkeeping) and 376 bytes of heap per mounted floppy folder. Flash: +1.0
to +2.0 KB. Boot, by cycle count of the loops at 180 MHz: ~35 us on core 0
(painting) and at most ~0.26 ms on core 1 before `listen_loop`, ~0.45 ms if
the SD ini fails to parse and the flash one is read too.

## Rules for new code

- A core stack is 4 KB, and the deepest path already uses ~2.6 KB. FatFS
  and the SD driver take ~830 bytes below any call that reaches the card,
  the driver's error report ~580 more.
- No `FIL` (~600 bytes), `FILINFO` (~290), `DIR`, sector buffer or path
  buffer as a local in anything that runs under a bus handler, a mount or
  a commit. Use the object's member, a file-static (say why it cannot be
  re-entered), a short-lived heap block (malloc returns NULL here), or -
  for a one-off question - a `noinline` helper.
- No `<stdio.h>` streams (`fprintf`, `fputs` to `stderr`): `printf` only.
- A Settings page in a file of its own is called from the dispatchers
  `form::build()` / `form::plan()`, not from under `build_here()` /
  `plan_here()`; `cmdForm` keeps its page name, header and `Plan` static
  ([settings-forms.md](settings-forms.md#core-1-stack)).
- New iniparser calls only at boot (`iniparser_getstring` and friends have
  1 KB frames).
- After a change on a deep path, run
  `scripts/stack_depth/stack_depth.py build/<elf> scripts/stack_depth/core1.py --unres`
  and compare with the table above; on hardware, read the mark.

## Open

- **Not measured on hardware yet.** The table is arithmetic; the marks
  from a real card (boot with folder mounts in the ini, F3 mounts, a save
  into a mounted folder, a Settings change, a Z80 reset) are the check.
- `rest_parse_and_handle` (core 0) parses the request line with `sscanf`
  (~900 bytes of stack); a hand-written split would take most of the
  depth out of the WiFi thread's deepest path.
- `create_fatfs_disk` (USB mode's first mount of blank flash, and the
  formatter) has a 1760-byte frame: 3352 bytes by this arithmetic, ~3.6 KB
  with the USB interrupt on top of it - inside 4 KB, not by much.
