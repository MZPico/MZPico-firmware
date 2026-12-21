# PicoRD RAM disk: port interface

The `[pico_rd]` device (user guide: [../devices.md](../devices.md#picord-ram-disk)),
seven ports from `base_port` (default `0x45`):

| Port | Function |
|------|----------|
| `+0` | Control: a read or write sets the position to 0 |
| `+1` | Data: the byte at the position; the position then advances, wrapping at `size` |
| `+2` / `+3` / `+4` | The position's bytes 2 / 1 / 0: a write replaces that byte and keeps the other two, a read returns it |
| `+5` | ADDRS: writes byte 0, 1, 2 of the position in turn; restarts at byte 0 after byte 2 and on any other port but `+6` |
| `+6` | ADDRI: skips forward by the byte written, wrapping at `size` |

The position is a 24-bit register; a value at or past `size` (the bytes are
written one at a time) is reduced modulo `size` at the next data access or
skip. (Before 2026-11 a write to `+2` ORed into byte 2 and a write to `+3`
cleared byte 2 instead of replacing byte 1.)
