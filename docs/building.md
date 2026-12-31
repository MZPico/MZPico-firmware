# Building from source

## Prerequisites

- a C/C++ build environment (`build-essential` or equivalent) and `cmake`;
- the ARM GCC toolchain (`gcc-arm-none-eabi`);
- **z88dk** (`z88dk.zcc` on the `PATH`) — it builds the Z80 programs (boot
  menu, explorer, Setup) that are embedded into the firmware.

On Linux these come from the package manager (z88dk as a snap); on Windows
use WSL, MSYS2 or the Arm GNU Toolchain installer.

> **Pin your z88dk version.** The snap follows the auto-updating
> `latest/edge` channel, and library behaviour (keyboard mappings, for
> example) changes between versions: `sudo snap refresh z88dk --hold`. The
> embedded Z80 programs rebuild only when their sources change — after a
> z88dk update, use a fresh build directory. The release builds use the
> snap's `beta` channel.

## Get the sources

```bash
git clone --recurse-submodules https://github.com/MZPico/MZPico-firmware.git
cd MZPico-firmware
```

## Configure and build

| CMake option | Values | Meaning |
|--------------|--------|---------|
| `BOARD` | `FRUGAL` / `DELUXE` | Board wiring, available devices |
| `FLASH_SIZE` | `2M` / `16M` | The Pico's flash size |
| `USE_PICO_W` | `ON` / `OFF` (default) | Pico W build: WiFi, cloud, REST API, NTP, NET |
| `VERSION` | e.g. `v0.7.0` | Version stamp, also appended to the file names |

Frugal board, original Pico (2 MB):

```bash
cmake -S . -B build -DBOARD=FRUGAL -DFLASH_SIZE=2M
cmake --build build -j$(nproc)
```

Deluxe board, Pico W:

```bash
cmake -S . -B build-w -DBOARD=DELUXE -DFLASH_SIZE=2M -DUSE_PICO_W=ON
cmake --build build-w -j$(nproc)
```

Frugal board, 16 MB purple clone: `-DBOARD=FRUGAL -DFLASH_SIZE=16M`.

16 MB together with `USE_PICO_W=ON` is not supported: too little RAM is left
for the default devices (CMake warns).

The build directory then holds `mzpico_<board>_<flash>[_w][_<version>].uf2`
(the firmware) and `mzpico_format_<flash>[_<version>].uf2` (the flash
formatter). The link fails if the firmware would overlap the flash
filesystem region, and the build fails if the
[firmware update](design/firmware-update.md) would call code in the flash it is
erasing (`scripts/fw_install_check.py`).

Your own builds are unsigned, and the card says so when it installs one. How
releases are signed, and how to try the update over the air with a server of
your own: [firmware update](design/firmware-update.md#signatures).

## Host tests

There is no hardware-independent test of the bus timing — the real test is an
MZ-800: boot the menu many times, run programs. These host-side tests cover
the protocol and storage logic:

| Test | Covers |
|------|--------|
| `bash tests/unicard_sim/run.sh` | The Unicard file interface and all MZPico extensions, replayed against the real device code |
| `bash tests/fw_update/run.sh` | The firmware update: damaged and wrong files, files in pieces on FAT and exFAT, the power cut at every step of the installation; signatures, and the download over a bad connection (needs `openssl`; the time a signature takes also `qemu-system-arm`) |
| `bash tests/receive/run.sh` | Files sent over WiFi: the real web server and the hand-over between the two cores, on sockets and two threads; broken connections, a full or failing card, wrong codes (needs `python3`; `curl` if it is there) |
| `bash tests/web_job/run.sh` | The web interface's server: jobs for core 1, the password and sessions with every attack the reviews found as a test, the page and the status it shows (needs `python3`) |
| `bash tests/web_page/run.sh` | The web interface's page: its own script run against the host card - setting the password, logging in, the status as it is shown - and its SHA-256 (needs `node` 18 or newer; skipped without) |
| `bash tests/cow_ramdisk/run.sh` | The COW RAM disk and learn on top of the real flash filesystem |
| `bash tests/net_queue/run.sh` | The NET multiplayer queues |
| `bash tests/clock_tz/run.sh` | The clock: time zone rules, summer time, setting the date and time |
| `bash tests/sound_levels/run.sh` | Sound volume and pan levels |
| `bash tests/ini_check/run.sh` | The configuration check: the default ini on every board, each problem and its record |
| `bash tests/sram_probe/run.sh` | The SRAM card against the ROM's own sequences: the probe, `EB`, `ES` |
| `bash tests/core_stack/run.sh` | The stack marks and the borrowed boot stack (needs `qemu-system-arm`) |
| `bash tests/wifi_secret/run.sh` | The scrambled WiFi password: the hash and cipher against their RFC vectors, round trips, another card, damage (also run by the unicard harness, which adds the Setup side: `tests/unicard_sim/wifi.cpp`) |

On the MZ-800 itself, small programs written by the scripts in `tests/`:
`make_stktest_mzf.py` (the depth both core stacks have reached,
[core stacks](design/core-stacks.md#measuring-on-the-card)) and
`make_srtest_mzf.py` (a refused write must leave no trace on the read-only
SRAM card).

## See also

- [Design notes](design/README.md) · [Release notes](../CHANGELOG.md)
