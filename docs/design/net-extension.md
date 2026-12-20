# MZPico NET extension (multiplayer relay)

Vendor commands 0xA0-0xA9 of the Unicard device, protocol and reference relay
in https://github.com/MZPico/BomberNet (`docs/net-protocol.md`). Same
implementation as mz800emu's `unimgr_net.c` (the browser player on
mzpico.com), so a game written against one works with the other.

- `src/mz_devices/unicard_net.{hpp,cpp}` (core 1): device-visible state
  (room, slot, frame window of 128 input vectors, messages, async CREATE/JOIN
  via status bit 6), JSON lines in and out. Errors in status byte 2 are
  per-command (6 build mismatch, 7 room unknown, 8 not in a room, 9 no link,
  10 bad parameter, 11 queue full). A relay line that found no room in the
  inbound ring (see below) sets state 5 DROPPED and error 11 in NETSTATUS
  and closes the socket.
- `src/net_relay.{hpp,cpp}` (core 0): one WebSocket per room to
  `ws://<cloud:net_relay>:<cloud:net_port>/net?...` (defaults
  `api.mzpico.com`, 80 - the plain-HTTP host; no TLS on the Pico), raw lwIP
  `tcp_*` inside `cyw43_arch_poll()`, masked client frames, ping/pong. The
  room is named in the URL because the production relay is a Durable Object
  per room. User-Agent `MZPico/<version> netq/1` (`MZPico netq/1` in a build
  without `-DVERSION`); up to v0.6.0 a bare `MZPico`.
- Between the cores: an outbound SPSC line queue (10 x 200 bytes) and an
  inbound SPSC byte ring of records (`NET_IN_RING`, 4 KB). Core 1 reads the
  ring only inside a NET command (its bus loop has no time to spare before
  /WAIT), so core 0 must keep everything that arrives meanwhile: it stores
  an `input` line as a binary record (frame, slot, bytes: 9 bytes for one
  byte per slot, ~450 fit) and any other line as text. A mark record at each
  new socket lets core 1 skip what the previous socket still delivered;
  after a close core 1 reads nothing until the next open's mark, and the
  loss count starts afresh at each open and close. A NET command drains at
  most PUMP_BUDGET (64 input records or 11 text lines), as EXWAIT holds
  the Z80 meanwhile.
  `netq/1` promises the relay exactly this, so it need not pace input lines
  (BomberNet `docs/net-protocol.md`); 10 lines that Z80 commands alone
  emptied (v0.6.0 and older) froze a match of three or more machines.
- INFO feature byte gains bit 0x08 on W builds; non-W builds answer the NET
  commands with "not implemented".
- Cost on the Deluxe 2M W build: +5.1 KB RAM (bss), +12 KB flash.
- `tests/unicard_sim/run.sh` compiles the new sources in (108 checks);
  `tests/net_queue/run.sh` feeds the inbound ring as core 0 would (a match
  start of 4 machines with no Z80 command, the overflow, a new socket,
  records across the ring's end, 1-4 input bytes, the pump cap, the
  request size).

Status 2026-09-11: builds (deluxe W, frugal), host harness green, NOT yet
run on hardware - needs a Pico W board on the bench: join a room hosted by
the browser player on staging.mzpico.com and watch the lobby, then a
lockstep match (BomberNet `bombernet.mzf`).
