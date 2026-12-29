#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <vector>

#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/pio.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/structs/sio.h"
#include "hardware/watchdog.h"
#include "hardware/vreg.h"

#include "common.hpp"
#include "bus.hpp"
#include "file.hpp"
#include "bus_io.pio.h"
#include "device.hpp"
#include "config.hpp"
#include "file_source.hpp"
#include "cached_source.hpp"
#include "qd_dir_source.hpp"

#include "mz_devices.hpp"
#include "fdc.hpp"
#include "mem_snoop.hpp"

#include "i2s_audio.hpp"

#include "ff.h"
#include "fatfs_disk.h"
#include "iniparser.h"
#include "embedded_mzf.hpp"
#include "card_info.hpp"
#include "clock.hpp"
#include "dev_ports.hpp"
#include "core_stack.h"
#ifdef WEB_SPIKE
#include "web_spike.hpp"
#endif
#ifdef USE_PICO_W
#include "cloud_fs.hpp"
#include "net_relay.hpp"
#include "heap_diag.h"
#include "wifi_secret.hpp"
#include "pico/cyw43_arch.h"
#endif

#include "hardware/regs/resets.h"
#include "hardware/structs/resets.h"
#include "hardware/resets.h"

#define SYSCLOCK 180000

// ---- PIO SM indices ----
#define SM_RESET 0
#define SM_READ  1
#define SM_WRITE 2
#define SM_SNOOP 3   // Deluxe: MZ-700 memory-mapped peripheral write snoop

FDCDevice *fdc;
QDDevice *qd;
volatile bool audio_sources_ready = false;  // Core1 signals when audio sources are ready

// Control pins
static const uint control_pins[] = { IORQ_PIN, RD_PIN, WR_PIN };
static const uint control_pins_count = sizeof(control_pins) / sizeof(control_pins[0]);

volatile bool shutting_down = false;
bool boot_after_restart = false;          // bus.hpp boot_create_exwait
volatile bool restart_requested = false;  // card_info.cpp card_restart

// ---- Globals ----
static PIO  pio = pio1;

// Program load offsets, needed to restart the bus SMs from their entry
// points when flushing pre-boot FIFO backlog (see listen_loop)
static uint bus_read_prog_offset;
static uint bus_write_prog_offset;

void blink(uint8_t cnt) {
#ifdef USE_PICO_W
    // On Pico W, GPIO25 is used internally by the CYW43 SPI; avoid direct access.
    // Optionally could use cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, value) after init.
    (void)cnt; // no-op to prevent WiFi conflicts
#else
    for (int i = 0; i < cnt; ++i) {
        gpio_put(25, true);
        sleep_ms(200);
        gpio_put(25, false);
        sleep_ms(200);
    }
#endif
}

// Z80 reset (core 0 IRQ). Normal path: SOFT reset - core 1 re-initializes
// device state in place during the reset pulse and keeps serving the bus,
// while core 0 (WiFi, audio) is untouched, so the WiFi association
// survives and the bus is live again before the Z80 leaves reset (which
// also wins the boot race by construction). Escape hatch preserving the
// old semantics: a reset while the previous soft reset is still pending
// (core 1 wedged in a long handler) or a second reset within 3 s does the
// full flush + reboot - the gesture users already make when wedged.
//
// Safety of the hard path's in-IRQ flush:
// - While core 1 is inside an actual flash program/erase, core 0 is
//   parked in the lockout IRQ, so THIS handler is hardware-deferred to a
//   flash-operation boundary - it cannot tear a flash op.
// - flash_guard_enter() parks core 1 (pre-lockout, a safe boundary) once
//   shutting_down is set, so the flush below runs single-context instead
//   of deadlocking two symmetric lockout initiators.
// - Per-operation f_sync durability plus the double-buffered MZP1 map
//   bound the damage of the remaining edge cases (e.g. mid-SD-write).
//
// NB: the reset SM runs on pio0 - clearing `pio` (pio1) here leaves the
// interrupt asserted and this handler storms, starving the SIO lockout
// IRQ (lower exception number wins on M0+). Historically masked because
// the handler rebooted without returning.
static volatile bool soft_reset_pending = false;
static volatile uint32_t last_soft_reset_ms = 0;
static volatile uint32_t last_reset_irq_ms = 0;

#ifdef WEB_SPIKE
// DIAGNOSTIC BUILD ONLY (#87): a stolen slice rides on soft_reset_pending
// too - the idle loop tests nothing more - but is told apart from a reset
// INSIDE the branch. reset_real is what "a reset is waiting" used to be read
// from the shared flag: the escape hatch must not take a waiting slice for
// a wedged core 1.
static volatile bool reset_real = false;
static volatile bool spike_stolen_wanted = false;
void spike_request_stolen(void) {
    spike_stolen_wanted = true;
    __asm volatile("" ::: "memory");
    soft_reset_pending = true;
}
#endif

// Settings RESTART (card_info.cpp card_restart): handled in listen_loop's
// soft-reset branch, which the idle loop already tests
void request_card_restart(void) {
    restart_requested = true;
    __asm volatile("" ::: "memory");
    soft_reset_pending = true;
}

RAM_FUNC static void reset_handler(void) {
    pio_interrupt_clear(pio0, 0);

    uint32_t now = to_ms_since_boot(get_absolute_time());

    // Coalesce IRQs closer than 500ms into one reset event: the reset SM
    // fires once per assertion, but mechanical bounce on the reset line
    // can assert several times per physical press (the SM's 30-sample
    // filter spans only ~2us). A distinct user press is always slower.
    uint32_t prev = last_reset_irq_ms;
    last_reset_irq_ms = now;
    if (prev != 0 && (now - prev) < 500) return;

    #ifdef WEB_SPIKE
    const bool waiting = reset_real || restart_requested;
    #else
    const bool waiting = soft_reset_pending;
    #endif
    if (waiting ||
        (last_soft_reset_ms != 0 && (now - last_soft_reset_ms) < 3000)) {
        // Escape hatch: full reboot with the old immediate semantics
        shutting_down = true;
        watchdog_enable(8000, 1); // wedge backstop should the flush hang
        // Core 1 may be inside a flash operation (a RAM-disk write-back, a
        // FatFS write): let it finish - it parks at its next one - before
        // this core starts flash work of its own (flash_fs.c)
        flash_fs_quiesce_core1(500000);
        MZDeviceManager::flushAll();
        watchdog_reboot(0, 0, 0);
        return;
    }
    #ifdef WEB_SPIKE
    reset_real = true;
    __asm volatile("" ::: "memory");
    #endif
    soft_reset_pending = true;
}

// Flush stale captures and restart the bus SMs from their entry points.
// Used at listen_loop startup (SMs captured long before devices existed,
// possibly stalled mid-capture on a full FIFO) and on Z80 soft reset.
RAM_FUNC static void restart_bus_sms(void) {
    pio_sm_set_enabled(pio, SM_READ, false);
    pio_sm_set_enabled(pio, SM_WRITE, false);
    pio_sm_clear_fifos(pio, SM_READ);
    pio_sm_clear_fifos(pio, SM_WRITE);
    pio_sm_restart(pio, SM_READ);
    pio_sm_restart(pio, SM_WRITE);
    pio_sm_exec(pio, SM_READ, pio_encode_jmp(bus_read_prog_offset));
    pio_sm_exec(pio, SM_WRITE, pio_encode_jmp(bus_write_prog_offset));
    pio_sm_set_enabled(pio, SM_READ, true);
    pio_sm_set_enabled(pio, SM_WRITE, true);
}

#ifdef WEB_SPIKE
// The end of a stolen slice. The Z80 is frozen by EXWAIT, at most one
// transaction is caught in a FIFO; it is served HERE, before the release:
// after it the Z80 samples /WAIT within a clock, and the hot path would
// assert it again too late (and for a port without EXWAIT never).
__attribute__((noinline)) RAM_FUNC static void spike_serve_pending_and_release(void) {
    uint8_t low_addr, high_addr = 0, data = 0;
    if (!pio_sm_is_rx_fifo_empty(pio, SM_READ)) {
        low_addr = pio_sm_get(pio, SM_READ) >> 24;
        auto fn = MZDeviceManager::flatReadFn[low_addr];
        if (fn) {
            MZDevice* dev = MZDeviceManager::flatReadDev[low_addr];
            #ifdef BOARD_DELUXE
            high_addr = pio_sm_get_blocking(pio, SM_READ) >> 24;
            #endif
            fn(dev, low_addr, &data, high_addr);
            acquire_data_bus_for_writing();
            write_data_bus(data);
            #ifdef BOARD_DELUXE
            pio_sm_put(pio, SM_READ, 1);
            #endif
            if (dev->isInterrupt()) set_interrupt();
            release_exwait();
            while (!(sio_hw->gpio_in & (1u << IORQ_PIN)));
            release_data_bus();
            spike::note_pending(1);
            return;
        }
        #ifdef BOARD_DELUXE
        pio_sm_get_blocking(pio, SM_READ);
        pio_sm_put(pio, SM_READ, 0);
        #endif
        spike::note_pending(2);
    }
    else if (!pio_sm_is_rx_fifo_empty(pio, SM_WRITE)) {
        #ifdef BOARD_DELUXE
        low_addr = pio_sm_get(pio, SM_WRITE) >> 24;
        high_addr = pio_sm_get_blocking(pio, SM_WRITE) >> 24;
        data = pio_sm_get_blocking(pio, SM_WRITE) >> 24;
        #else
        uint32_t raw_bus = pio_sm_get(pio, SM_WRITE);
        low_addr = (raw_bus >> 16) & 0xFF;
        data = (raw_bus >> 24) & 0xFF;
        #endif
        auto fn = MZDeviceManager::flatWriteFn[low_addr];
        if (fn) {
            MZDevice* dev = MZDeviceManager::flatWriteDev[low_addr];
            fn(dev, low_addr, data, high_addr);
            if (dev->isInterrupt()) set_interrupt();
        }
        spike::note_pending(3);
    }
    else spike::note_pending(0);
    release_exwait();
}
#endif

#ifdef WEB_SPIKE
// Both out of line: listen_loop's own machine code must not change with the
// spike (compare the disassembly of the path to set_exwait()).
//
// A stolen slice (#87), when one is wanted and no reset or restart waits:
// hold the Z80 where it is, work, serve what it was about to do, let it go.
// No reset, no flush. EXWAIT IS ASSERTED ALREADY (the first thing the branch
// does - later than the hot path ever asserts it, a read that just started
// would get away with an undriven bus). True: back to the loop; false: a
// reset or a restart waits, EXWAIT released as the reset path expects.
__attribute__((noinline)) RAM_FUNC static bool spike_stolen_slice(void) {
    if (reset_real || restart_requested) { release_exwait(); return false; }
    if (spike_stolen_wanted) {
        spike_stolen_wanted = false;
        spike::run_slice();
    }
    // also with nothing wanted (the flag seen before the request's other
    // half): never fall into the reset path without a reset
    spike_serve_pending_and_release();
    // clear, then look again: a reset or a slice asked for meanwhile set the
    // flag before this cleared it
    soft_reset_pending = false;
    __asm volatile("" ::: "memory");
    if (reset_real || restart_requested || spike_stolen_wanted) soft_reset_pending = true;
    return true;
}

// The end of a real soft reset: the same clear-then-look-again
__attribute__((noinline)) RAM_FUNC static void spike_reset_done(void) {
    reset_real = false;
    soft_reset_pending = false;
    __asm volatile("" ::: "memory");
    if (reset_real || spike_stolen_wanted) soft_reset_pending = true;
}
#endif

RAM_FUNC static void listen_loop(void) {
    uint8_t low_addr = 0;
    uint8_t high_addr = 0;
    uint8_t data = 0;
    #ifndef BOARD_DELUXE
    uint32_t raw_bus = 0; // frugal: one 16-bit addr+data write capture
    #endif

    restart_bus_sms();

    // Ensure the flat fast-path tables reflect the final device config
    MZDeviceManager::buildFlatTables();

    // Hot path: flat single-listener dispatch in v0.2.0 shape and order.
    // The lookups before set_exwait() are timing-critical: the Z80 samples
    // /WAIT ~423ns after IORQ falls, and marginal boards have little slack
    // beyond that - keep this path to a bare minimum of loads.
    while (true) {
        if (!pio_sm_is_rx_fifo_empty(pio, SM_READ)) {
            low_addr = pio_sm_get(pio, SM_READ) >> 24;
            auto fn = MZDeviceManager::flatReadFn[low_addr];
            if (fn) {
                MZDevice* dev = MZDeviceManager::flatReadDev[low_addr];
                if (MZDeviceManager::flatExwait[low_addr]) set_exwait();
                #ifdef BOARD_DELUXE
                // The high address arrives as a second FIFO word ~75ns after
                // the low byte; popping it after set_exwait keeps the
                // dispatch deadline unaffected by the second capture.
                high_addr = pio_sm_get_blocking(pio, SM_READ) >> 24;
                #endif
                fn(dev, low_addr, &data, high_addr);
                acquire_data_bus_for_writing();
                write_data_bus(data);
                #ifdef BOARD_DELUXE
                // Verdict word for the read SM: 1 = serve. Only now, with the
                // byte already on the pins, does it turn the data transceiver
                // toward the Z80, immediately before /WAIT is released. A
                // served port never sees a stale or floating byte driven onto
                // the bus (v0.3.1 flipped before the handler, with the pins
                // still inputs: ~1 in 10^4 reads corrupt on one layout), and
                // the SM never has to sample /RD to learn the Z80 gave up
                // (that abandoned served reads on the other layout). Exactly
                // one word per read: the drain path below sends the 0.
                pio_sm_put(pio, SM_READ, 1);
                #endif

                if (dev->isInterrupt()) set_interrupt();
                if (MZDeviceManager::flatExwait[low_addr]) release_exwait();
                while (!(sio_hw->gpio_in & (1u << IORQ_PIN)));
                release_data_bus();
            }
            #ifdef BOARD_DELUXE
            else {
                // Drain the high-address word even when no device listens on
                // this port, otherwise the RX FIFO desyncs; then tell the SM
                // not to drive the bus (verdict 0). Fast: the Z80 is not held
                // by EXWAIT on an unserved port.
                pio_sm_get_blocking(pio, SM_READ);
                pio_sm_put(pio, SM_READ, 0);
            }
            #endif
        }
        else if (!pio_sm_is_rx_fifo_empty(pio, SM_WRITE)) {
            #ifdef BOARD_DELUXE
            low_addr = pio_sm_get(pio, SM_WRITE) >> 24;
            #else
            // Single 16-bit capture: low address (GPIO 0-7) in bits 23:16,
            // write data (GPIO 8-15) PIO-latched in bits 31:24 - the data
            // byte is valid even if this loop runs late (no read_data_bus
            // race against the end of the Z80 cycle).
            raw_bus = pio_sm_get(pio, SM_WRITE);
            low_addr = (raw_bus >> 16) & 0xFF;
            #endif
            auto fn = MZDeviceManager::flatWriteFn[low_addr];
            if (fn) {
                MZDevice* dev = MZDeviceManager::flatWriteDev[low_addr];
                if (MZDeviceManager::flatExwait[low_addr]) set_exwait();
                #ifdef BOARD_DELUXE
                // The PIO captures high address and data as further FIFO words,
                // so the data byte is valid even if this loop runs late.
                high_addr = pio_sm_get_blocking(pio, SM_WRITE) >> 24;
                data = pio_sm_get_blocking(pio, SM_WRITE) >> 24;
                #else
                data = (raw_bus >> 24) & 0xFF;
                #endif
                fn(dev, low_addr, data, high_addr);
                if (dev->isInterrupt()) set_interrupt();
                if (MZDeviceManager::flatExwait[low_addr]) release_exwait();
            }
            #ifdef BOARD_DELUXE
            else {
                // Drain the high address and data words even when no device
                // listens on this port, otherwise the RX FIFO desyncs.
                pio_sm_get_blocking(pio, SM_WRITE);
                pio_sm_get_blocking(pio, SM_WRITE);
            }
            #endif
        }
        else if (soft_reset_pending) {
            // A Settings RESTART rides on this flag (request_card_restart):
            // the idle loop must not test one more variable per pass - its
            // length is the latency to the next set_exwait(), a hard,
            // board-dependent budget (see the Deluxe bus timing notes).
            // Answered already: the Z80 waits without touching the card,
            // so the flush holds no /WAIT.
            #ifdef WEB_SPIKE
            set_exwait();       // first: see spike_stolen_slice
            if (spike_stolen_slice()) continue;
            #endif
            if (restart_requested) card_restart_now();
            // Z80 soft reset: the bus is quiet (Z80 held in reset), so
            // this runs within the reset pulse. Devices return to
            // power-on register state, mounted images and core 0 (WiFi
            // association, audio) persist. Sound chips are deliberately
            // untouched - like the real 8253/SN76489 they have no reset
            // line; the monitor re-initializes them through the bus.
            MZDeviceManager::flushAll();
            MZDeviceManager::softResetAll();
            restart_bus_sms();
            release_exwait();
            release_interrupt();
            last_soft_reset_ms = to_ms_since_boot(get_absolute_time());
            #ifdef WEB_SPIKE
            spike_reset_done();
            #else
            soft_reset_pending = false;
            #endif
        }
    }
}

static void init_gpio(void) {
    #if (ADDR_BUS_BASE != DATA_BUS_BASE)
        for (int i = 0; i < ADDR_BUS_COUNT; ++i) {
            gpio_init(ADDR_BUS_BASE + i);
            gpio_set_dir(ADDR_BUS_BASE + i, GPIO_IN);
        }
    #endif

    for (int i = 0; i < DATA_BUS_COUNT; ++i) {
        gpio_init(DATA_BUS_BASE + i);
        gpio_set_dir(DATA_BUS_BASE + i, GPIO_IN);
        gpio_set_slew_rate(DATA_BUS_BASE + i, GPIO_SLEW_RATE_FAST);
    }

    for (size_t i = 0; i < control_pins_count; ++i) {
        gpio_init(control_pins[i]);
        gpio_set_dir(control_pins[i], GPIO_IN);
        gpio_pull_up(control_pins[i]);
    }

    #ifdef BOARD_DELUXE
        for (size_t i = 0; i < 4; ++i) {
            gpio_init(EN0_PIN + i);
            gpio_set_dir(EN0_PIN + i, GPIO_OUT);
            // Minimal edge rate on the transceiver gate lines: they only
            // drive a few pF of LVC245 enable/dir inputs, and fast edges
            // here couple into adjacent bus/control traces on marginal
            // layouts. The pio settle loops (~40ns) absorb the slower edge.
            gpio_set_slew_rate(EN0_PIN + i, GPIO_SLEW_RATE_SLOW);
            gpio_set_drive_strength(EN0_PIN + i, GPIO_DRIVE_STRENGTH_2MA);
            gpio_set_function(EN0_PIN + i, GPIO_FUNC_PIO1);
        }
    #endif

    gpio_init(INT_PIN);
    gpio_init(EXWAIT_PIN);
    gpio_init(RESET_PIN);
    gpio_set_dir(INT_PIN, GPIO_IN);
    gpio_set_dir(EXWAIT_PIN, GPIO_IN);
    gpio_set_dir(RESET_PIN, GPIO_IN);
    gpio_set_pulls(INT_PIN, false, false);
    gpio_set_pulls(EXWAIT_PIN, false, false);
    gpio_set_slew_rate(EXWAIT_PIN, GPIO_SLEW_RATE_FAST);

}

std::string stripTrailingNumbers(const std::string& s) {
    size_t end = s.size();
    while (end > 0 && std::isdigit(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(0, end);
}

// Comma-separated port list: "0xD8, 0xD9" or decimal. The parsing is
// dev_parse_ports (dev_ports.cpp), shared with the Settings pages and the
// INICHECK test-parse so the three cannot disagree. No <sstream>: it drags libstdc++'s whole
// locale/iostream machinery (wchar_t time_get..., ~100 KB) into an image
// that must stay below the flash_fs boundary.
static std::vector<uint8_t> parsePortsList(const char* s) {
    uint8_t ports[32];   // a device has at most MAX_DEVICE_PORTS (16)
    int n = dev_parse_ports(s, ports, sizeof(ports));
    if (n > (int)sizeof(ports)) n = sizeof(ports);   // too many either way: setPortsList refuses
    return std::vector<uint8_t>(ports, ports + n);
}

// Helper to create consecutive port list from base_port and count
static std::vector<uint8_t> createConsecutivePorts(uint8_t basePort, uint8_t count) {
    std::vector<uint8_t> ports;
    for (uint8_t i = 0; i < count; ++i) {
        ports.push_back(basePort + i);
    }
    return ports;
}

void halt(void) {
    while (true)
        tight_loop_contents();
}


// iniparser_load's frames come to ~8.2 KB (five 1 KB line buffers in
// iniparser_load_file, a FIL, sscanf): twice the 4 KB core stack. It runs
// on a stack borrowed from the still unused top of the heap (core_stack.h)
static void *ini_load(void *path) {
    return iniparser_load(static_cast<const char *>(path));
}
static dictionary *ini_load_big_stack(const char *path) {
    const uint32_t denied = core_stack_borrow_denied();
    dictionary *ini = static_cast<dictionary *>(
        core_stack_call_borrowed(ini_load, const_cast<char *>(path)));
    // An ini larger than the heap: iniparser returns what it read so far
    // as if it were all of it. Sections would be missing without a trace
    // and no device would fit beside it - it counts as unreadable instead
    // (the other ini is tried)
    if (ini && core_stack_borrow_denied() != denied) {
        iniparser_freedict(ini);
        ini = nullptr;
    }
    return ini;
}

// Everything before the bus is served. A function of its own, never
// inlined: its frame (strings, port vectors) is gone again when
// device_main1 enters listen_loop, instead of lying under every bus
// handler for good (it was 616 bytes of the core-1 stack).
static void __attribute__((noinline)) boot_devices(void) {
    // Ensure this core can be safely locked out during flash operations
    multicore_lockout_victim_init();
    boot_after_restart = card_restart_marker_take();
    mount_devices();
    // Clean up temporary cloud files: purge flash:/tmp directory on startup

    dictionary *ini = nullptr;
    // No FILINFO (~280 bytes with LFN): only the existence is asked
    if (f_stat("sd:/mzpico.ini", nullptr) == FR_OK) {
        ini = ini_load_big_stack("sd:/mzpico.ini");
        if (ini) picoConfigPath = "sd:/mzpico.ini";
    }
    if (!ini) {
        ini = ini_load_big_stack("flash:/mzpico.ini");
        if (ini) picoConfigPath = "flash:/mzpico.ini";
    }
    if (!ini) {
        halt();
    }
    // [clock] timezone and ntp_server (every board: the zone also dates
    // files). Only two dictionary lookups and two string copies here - the
    // RTC start and the zone parse wait for the first use (clock_ensure)
    clock_boot_init(iniparser_getstring(ini, "clock:timezone", ""),
                    iniparser_getstring(ini, "clock:ntp_server", ""));
    int sectionNumber = iniparser_getnsec(ini);

    for (int i=0; i < sectionNumber; i++) {
        std::string sectionName = iniparser_getsecname(ini, i);
        if (sectionName == "menu" || sectionName == "explorer") {
            SectionConfig config;

            // Get number of keys in this section
            int keyCount = iniparser_getsecnkeys(ini, sectionName.c_str());
            if (keyCount <= 0)
                continue;

            // Allocate array to hold key pointers
            const char **keys = new const char*[keyCount];

            // Fill keys[]; function returns number of keys found
            iniparser_getseckeys(ini, sectionName.c_str(), keys);

            for (int k = 0; k < keyCount; ++k) {
                std::string fullKey = keys[k] ? keys[k] : "";
                std::string keyName = fullKey;

                // Remove "section:" prefix
                std::string prefix = sectionName + ":";
                if (keyName.rfind(prefix, 0) == 0)
                    keyName = keyName.substr(prefix.length());

                const char *value_cstr = iniparser_getstring(ini, fullKey.c_str(), "");
                std::string value = value_cstr ? value_cstr : "";

                config.emplace_back(keyName, value);
            }

            delete[] keys;
            picoConfig.emplace_back(sectionName, std::move(config));
        } else { // devices
            std::string devName = stripTrailingNumbers(sectionName);

            MZDevice* dev = MZDeviceManager::createDevice(devName, sectionName);
            if (!dev) {
                // Unknown type OR the device object allocation failed on a
                // tight heap. Keep booting, but leave a trace: a silently
                // missing device (say, unicard) presents as a dead menu with
                // no clue otherwise.
                printf("%s: not created (unknown type or out of RAM)\n",
                       sectionName.c_str());
                continue;
            }
            if (!dev->supportedOnBoard()) {
                // This board variant can't support the device (e.g. psg/ctc
                // need the Deluxe I2S/snoop hardware). Skip it BEFORE port
                // registration - a dead device must not consume one of the
                // MAX_DEVICES_PER_PORT listener slots on a shared port -
                // and keep booting: same policy as the out-of-RAM skip.
                printf("%s: not supported on this board, skipping\n",
                       sectionName.c_str());
                MZDeviceManager::disableDevice(dev);
                continue;
            }
            bool enabled = (bool)iniparser_getboolean(ini, (sectionName + ":enabled").c_str(), true);
            if (!enabled)
                MZDeviceManager::disableDevice(dev);

            // Get explicit port configuration from INI
            const char* read_ports_str  = iniparser_getstring(ini, (sectionName + ":read_ports").c_str(), "");
            const char* write_ports_str = iniparser_getstring(ini, (sectionName + ":write_ports").c_str(), "");
            auto read_ports  = parsePortsList(read_ports_str);
            auto write_ports = parsePortsList(write_ports_str);

            // If explicit lists not provided, try base_port shorthand
            if (read_ports.empty() && write_ports.empty()) {
                const char* base_port_str = iniparser_getstring(ini, (sectionName + ":base_port").c_str(), "");
                if (base_port_str && *base_port_str) {
                    // base_port provided: let device decide how to apply it
                    uint8_t basePort = (uint8_t)std::strtoul(base_port_str, nullptr, 0);
                    auto ports = dev->applyBasePort(basePort);
                    read_ports = ports.first;
                    write_ports = ports.second;
                } else {
                    // No config provided: use device defaults
                    read_ports = dev->getReadPorts();
                    write_ports = dev->getWritePorts();
                }
            }

            // Configure device with resolved ports
            int ret = MZDeviceManager::setPortsList(dev, read_ports, write_ports);
            if (ret)
                halt();

            if (!enabled)
                continue;
            dev->init();
            ret = dev->readConfig(ini);
            if (ret == E_DEVICE_NO_MEMORY) {
                // The device's RAM buffers don't fit this variant's heap
                // (see docs/configuration.md#ram-budget). Boot WITHOUT the device:
                // the running machine (with this device missing from the
                // explorer) is diagnosable, a halted boot is not.
                MZDeviceManager::disableDevice(dev);
                continue;
            }
            if (ret)
                halt();
            if (devName == "fdc")
                fdc = (FDCDevice *)dev;
            else if (devName == "qd")
                qd = (QDDevice *)dev;
            else if (devName == "psg")
                (void)dev;
        }
    }
    
    // Signal core0 that device initialization is complete and audio sources are ready
    // Use memory barrier to ensure all writes are visible to core0
    __asm volatile("" ::: "memory");
    #if defined(BOARD_DELUXE) || defined(USE_PICO_W)
    audio_sources_ready = true;
    #endif


    #ifdef USE_PICO_W
    // Read WiFi credentials from cloud section
    const char *ssid = iniparser_getstring(ini, "cloud:wifi_ssid", "");
    const char *pass = iniparser_getstring(ini, "cloud:wifi_password", "");
    // A scrambled password is only remembered here (a copy): core 0 decodes
    // it before its first join (wifi_secret.hpp). The plain key wins.
    wifi_secret::boot(pass, iniparser_getstring(ini, "cloud:wifi_password_enc", ""));
    if (ssid && ssid[0]) {            // no password = an open network
        if (!pass) pass = "";
        CloudWifiConfig wifi_cfg{ssid, pass, static_cast<uint32_t>(pass[0] ? CYW43_AUTH_WPA2_AES_PSK : CYW43_AUTH_OPEN), 5};
        cloud_wifi_set_config(wifi_cfg);
    }
    // Multiplayer relay (ws://<host>:<port>/net, plain HTTP: the MZPico speaks no TLS)
    net_relay_set_config(iniparser_getstring(ini, "cloud:net_relay", "api.mzpico.com"),
                         static_cast<uint16_t>(iniparser_getint(ini, "cloud:net_port", 80)));
    #endif

    iniparser_freedict(ini);
}

void device_main1(void) {
    boot_devices();
    // Boot's stack depth is noted and the stack painted afresh, so the
    // high-water mark reported from here on is the bus handlers' own
    // (core_stack.h; tens of microseconds, in /api/heap "boot_done_us")
    core_stack_boot_done();
    listen_loop();
}

void device_main() {
    set_sys_clock_khz(SYSCLOCK, true);
    init_gpio();


    // Initialize lockout on this core before launching the other core
    multicore_lockout_victim_init();

#ifdef USE_PICO_W
    heap_diag_init();   // arm the heap lock before core 1 starts allocating
#endif
    #ifdef BOARD_DELUXE
    mem_snoop_alloc();  // first heap block: its alignment slack stays reusable
    #endif
    // Both core stacks get a pattern for the high-water mark and the
    // overflow canary (core_stack.h). ~8 KB of word stores, tens of
    // microseconds (its own time is in /api/heap "paint_us"), before core 1
    // exists.
    core_stack_paint();
    multicore_launch_core1(device_main1);

    #ifdef BOARD_DELUXE
        bus_read_prog_offset  = bus_read_deluxe_init(pio, SM_READ,  ADDR_BUS_BASE, RD_PIN);
        // The write program hosts two entry points; the restartable I/O
        // entry is io_entry, and the base doubles as the snoop SM's home
        uint write_prog_base  = bus_write_deluxe_init(pio, SM_WRITE, ADDR_BUS_BASE, WR_PIN);
        bus_write_prog_offset = write_prog_base + bus_write_deluxe_offset_io_entry;
        bus_mem_snoop_init(pio, SM_SNOOP, ADDR_BUS_BASE, write_prog_base);
        mem_snoop_start(pio, SM_SNOOP);
    #else
        bus_read_prog_offset  = bus_read_frugal_init(pio, SM_READ,  ADDR_BUS_BASE, RD_PIN);
        bus_write_prog_offset = bus_write_frugal_init(pio, SM_WRITE, ADDR_BUS_BASE, WR_PIN);
    #endif


    bus_reset_init(pio0, SM_RESET);
    irq_set_exclusive_handler(PIO0_IRQ_0, reset_handler);
    // Below the multicore lockout IRQ (SIO, default priority): core 1's
    // flash operations can park this core even while the reset handler
    // runs - the escape hatch waits for them (flash_fs_quiesce_core1)
    irq_set_priority(PIO0_IRQ_0, PICO_LOWEST_IRQ_PRIORITY);
    irq_set_enabled(PIO0_IRQ_0, true);
    pio_set_irq0_source_enabled(pio0, pis_interrupt0, true);

    // NOTE: the A8PicoCart-inherited cold-boot workaround lived here for
    // years: on a non-watchdog boot, busy_wait 100ms + watchdog_reboot, so
    // every power-up booted TWICE. Removed after hardware-measured boot
    // telemetry showed (a) the first pass reaches a fully working
    // listen_loop anyway, and (b) the ~102ms it burned was most of the
    // power-on budget: the MZ-800's one-shot IPL boot probe lands ~180ms
    // after power-on and readiness is ~71ms (2M) / ~97ms (16M) per pass -
    // with the double boot, 2M builds won the race by ~10ms and 16M builds
    // deterministically LOST it (the field symptom: no menu at power-up,
    // works after one reset press). The Z80 soft-reset path provides the
    // clean re-init the reboot used to approximate, and the escape hatch
    // (double reset press -> flush + watchdog_reboot) still covers a
    // genuinely wedged cold boot.

    // Wait for core1 to finish device initialization and register audio sources
    // Use memory barrier to ensure we see the latest value.
    // Pico W, also without sound: WiFi must not start while the devices are
    // being created - its start takes 5.1 KB of heap for the unpacking of
    // the chip's firmware (#72, src/wifi_fw.c), which a device that only
    // just fits would lose the race for.
    #if defined(BOARD_DELUXE) || defined(USE_PICO_W)
    while (!audio_sources_ready) {
        tight_loop_contents();
    }
    __asm volatile("" ::: "memory");
    #endif
    
    // Initialize shared I2S audio hardware on core0 (if audio sources were registered)
    // Audio only works on DELUXE board where GPIOs 12,13,14 are not used for data bus
    #ifdef BOARD_DELUXE
    if (i2s_audio_has_sources()) {
        int result = i2s_audio_init_on_core0();
        if (result != 0) {
            printf("Warning: Failed to initialize I2S audio on core0 (error %d)\n", result);
        }
    }
    #endif

#ifdef USE_PICO_W
    cloud_init();
#else
    // Without WiFi, core0 just processes audio sources in tight loop
    while(1) {
        i2s_audio_poll();
        tight_loop_contents();
    }
#endif
}
