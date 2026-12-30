# COW RAM disk and learn: technical details

The full technical description of `mode=cow` and `learn` (moved from the README for v0.7.0). User-level guide: [../ramdisk-cow.md](../ramdisk-cow.md).

## `mode=cow`: a large, fast RAM disk from a flash image

A file-backed disk serves the Z80 through a 128-byte window of the file, so
every access outside the window waits for FatFS (about 96 wait states on
average for scattered reads) — too slow for software that streams from a
RAM disk, such as the Prince of Persia port. `mode=cow` instead reads an
image file in the **internal flash volume** directly through the RP2040's
memory-mapped flash (XIP), and keeps every 1 KB block the Z80 changes in a
small SRAM pool (copy-on-write). Reads and writes run without FatFS, at
about the speed of a RAM-backed disk.

```ini
[ramdisk]
image=flash:/POP800RD.IMG
mode=cow
cow_pool=72
size=512K
```

- **The image**: a raw RAM-disk dump, page 0 first, 64 KB a page, on the
  `flash:` volume (copy it there over USB: power the MZPico from USB with
  the MZ-800 off, and it appears as the `MZ800PICO` drive), at least
  `size` bytes — or none at all, see *learn*. **Learn is on by default
  (v0.7.0)**: the card appends a 512-byte trailer to the file and writes
  changed blocks back into it when the pool runs full, so the image
  changes. To keep a prepared image exactly as copied, set `learn=false`:
  the file is then never written, the pool starts empty at every card
  power-up, and the disk holds exactly the image.
- **Writes** compare with the image first: a byte equal to what the block
  already holds changes nothing and costs no pool space (an MZ-800 program
  that copies its data onto the disk from floppy uses almost none).
  The first differing byte of a block copies its 1 KB into the pool.
- **The pool** lives like a real MZ-1R18's RAM: it survives MZ-800 resets
  and is lost at power-off (and at the double-reset reboot). A block that
  becomes equal to the image again is reclaimed when the pool fills up.
  **Without learn, if the pool is full and nothing is reclaimable, the
  write is lost**: it is counted (`drops`, the address in `last_drop`) and
  the state reads `pool_full` until the pool is cleared — raise `cow_pool`
  (or use learn) if that happens. REST (Pico W): `GET /api/ramdisk` shows
  the pool and learn (a short form inside `GET /api/heap`);
  `POST /api/ramdisk/clear` empties it at the next MZ-800 reset.
- **RAM**: `cow_pool` KB plus about 6 bytes per KB of disk (3 KB for
  512 KB), allocated at boot. On a Pico W a cloud file load (up to 49 KB)
  takes what the heap can give and borrows the rest from free pool slots
  (only empty ones, or ones equal to the image again — never a slot holding
  a change); they return when the file is closed, before the program runs.
  After software that fills the pool (Prince of Persia uses ~64 of the 72
  slots) a large cloud file may not fit: the explorer's F1 panel shows the
  current limit (`Cloud max`). Learn mode frees slots by writing back;
  without it, power-off or `/api/ramdisk/clear` (applied at the next
  MZ-800 reset) empties the pool.
- **Changing the image while it is in use**: the running disk is a
  snapshot of the image as it was at power-up. Flash writes never stop or
  disturb it (an access waits out a flash erase/program). When the file is
  rewritten, replaced (delete + copy) or deleted, each 1 KB block whose
  flash sectors get written or trimmed is first copied into the pool from
  the old sectors and kept there (`preserved`, `pinned`; such blocks are
  never reclaimed or written back and survive a clear). Only if the pool
  has no slot left for one is it lost: it then reads the new data, its
  sectors are counted in `lost` and the state reads `image_changed` until
  the next power-up — the disk never switches content silently. A new
  image takes effect at the next power-up; replace it with the MZ-800 off
  (over USB) to keep the pool free.
- If the image is not on `flash:`, too short (without learn), or the
  disk does not fit in RAM, the RAM disk is skipped at boot and
  `/api/ramdisk` says why.

### learn: a self-learning image

With `learn` no prepared image is needed: the card makes one and fills it
with what the software writes, so the next boot is served from flash.

```ini
[ramdisk]
image=flash:/POP800RD.IMG
mode=cow
size=512K
```

- **A missing image is created blank**, before the Z80 can reach the
  disk (EXWAIT held): the file's clusters are allocated and their flash
  pages trimmed, so every sector reads as **0x00** (FatFS's own value for a
  never-written sector; one shared zero page in the firmware serves them).
  No data is written: about half a second (`learn.create_ms`), mostly map
  syncs. Free clusters are trimmed first, so the pages of files deleted
  over USB or by older firmware become usable. The file is `size` + 512
  bytes: the last sector, the *trailer*, holds the learn state. A short
  image is recreated only if it is a learn image (a larger `size=`) or
  with `learn=true`; a short prepared image is an error, never thrown away.
- **Write-back**: when the pool is full and nothing is reclaimable, the
  least recently written dirty blocks (a clock over the slots) are written
  into the image file — their content becomes the image's — and freed, so
  no write is dropped. It happens inside the port write that needed the
  slot, with the Z80 held in WAIT, in batches of `learn_batch` blocks
  (4 KB: about one flash erase + 8 page programs, ~50 ms, at most ~100 ms
  with a map sync). Only halves that differ are written. The flash map
  and the learn state (trailer) are synced every `learn_sync` blocks
  (`64`), once a write-back burst has been quiet for `learn_sync_ms`
  (`2000`: at the next RAM-disk addressing write, ~50-100 ms, at most once
  per burst - so a session with a few write-backs that ends by power-off
  keeps them), and after an MZ-800 reset - not during it: a reset does no
  flash work and never holds the Z80; that work waits for the next
  RAM-disk address write, like a write-back.
- **Stalls and when they happen.** A flash write stalls XIP, so the Z80
  must wait; core 1 does the work itself (it is the only flash user in
  MZ-800 mode, and inside a port write no other device can be accessed).
  Nothing is written from an interrupt, from core 0, or while the bus is
  idle (a flash operation started there would leave the next I/O of any
  device unanswered). A stall is therefore only ever a need: in practice the
  first boot of a program, which fills the disk with data the image lacks.
  Once the image has learned the boot, later boots match it and play's
  working set stays in the pool. `learn_reserve=N` keeps N slots free
  ahead of need during such a learning burst (off: it only added writes in
  the Prince of Persia trace).
- **Hot blocks**: a block written back in two different sessions (or
  twice in one) is scratch whose content differs every time — PoP's room
  shadow, caches, the measured speed byte. It is marked **volatile**
  (persisted in the trailer, for the first 1,184 KB of the disk): never
  chosen as a write-back victim while another block can free a slot, and
  its write-backs don't count against convergence. If only volatile blocks
  are left when the Z80 needs a slot, one of them is still written back
  (`vol_forced`) rather than the write lost: the image then churns only by
  what the pool cannot hold. Blocks equal to the image again (the size
  probe's restored markers) are always freed first, before any
  write-back. A relearn clears the marks.
- **Convergence**: a *session* runs from one MZ-800 reset, or card
  power-up, to the next (a session ended by power-off is closed at the
  next power-up from what the trailer recorded; a learning session marks
  itself there at its first RAM-disk access). The state is `learning`
  until `learn_converge` consecutive sessions with RAM-disk activity pass
  without a write-back of a non-volatile block, then `ok`. A new
  version of the software writes data that differs from the image, its
  first boot writes back again and the state returns to `learning` by
  itself. `frozen` turns the write-back off (the pool then works as
  without learn, writes beyond it are dropped): `learn=frozen`,
  `POST /api/ramdisk/freeze`, or `learn_freeze_after=N` consecutive
  sessions that still write back (software whose working set exceeds the
  pool). `POST /api/ramdisk/unfreeze` resumes learning.
- **Re-learning from scratch**: `POST /api/ramdisk/relearn` blanks the
  image in place at the next MZ-800 reset (its sectors trimmed, the pool
  emptied, state `learning`); or delete the file with the MZ-800 off.
- **Wear cap**: at most `learn_cap` blocks are written back per hour
  (a token bucket, full at power-up: 1024 blocks ≈ 1 MB ≈ 260 sector
  erases). Beyond it the disk drops writes like plain cow, counts them
  (`learn.cap_drops`) and reads `capped` until tokens refill. flash_fs
  spreads erases over the whole volume, so even a program writing back
  continuously wears a 100,000-cycle chip for decades; `learn.wear_ppm`
  estimates the wear (all learn erases ever over the volume's sectors, in
  millionths of the endurance).
- **Power loss** during a write-back leaves the volume consistent (the
  double-buffered map, pages quarantined until the next sync): the image
  then holds, sector by sector, either the old or the new content, and the
  next boot simply learns again what was lost. The pool's last dirty
  blocks are never written at power-off (the disk is RAM, after all); the
  boot rewrites them into the pool.
- `GET /api/ramdisk` → `learn`: `state` (`learning`, `ok`, `frozen`,
  `capped`, `flash_full`, `image_gone`, `off`), `writebacks` (stalls),
  `blocks`, `sectors`, `flash_bytes`, `stall_ms`, `stall_max_ms`,
  `erases`, `syncs`, `tokens`, `cap_drops`, `fails`, and from the trailer
  `sessions`, `clean_sessions`, `dirty_sessions`, `relearns`,
  `blocks_total`, `erases_total`, `wear_ppm`, `volatile` (hot blocks),
  `vol_skips`, `vol_forced`, `session_vol`; `fs_erases`,
  `fs_copy_erases`, `fs_map_syncs` count all flash_fs work since power-up;
  `resets`, `reset_us` (the last reset's handling), `persists`,
  `persist_ms`, `persist_due` show the deferred reset work.
- **Prince of Persia** (host replay of a real RAM-disk trace, a blank
  512 KB image, typical flash timings): the first session writes back
  436 blocks (857 sectors, 428 KB, 113 erases) in 109 stalls of up to
  ~100 ms, 5.8 s in all (5.2 s of them in the 18 s boot, the rest in the
  title); play writes nothing back. Over ten further sessions (resets and
  power cycles, the title/story run from 0.1x to 3x with different
  scratch each time) nothing is written back and the state reaches `ok`
  at session 4; the pool peaks at 72 of 72 with no drop. With a pool too
  small for the scratch (40 KB) the hot-block rule marks 51 blocks
  volatile (the 1:0000-7FFF room shadow, the page-6 caches, the speed
  byte's block, the probe blocks), convergence still comes at session 4,
  and nothing is dropped.

