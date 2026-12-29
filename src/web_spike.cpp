// DIAGNOSTIC BUILD ONLY: see web_spike.hpp
#include "web_spike.hpp"

#include <cstdio>
#include <cstring>
#include "pico/stdlib.h"
#include "common.hpp"
#include "ff.h"
#include "mz_devices.hpp"

namespace spike {

volatile bool armed_b = false;

namespace {

// the request, written by core 0 before a slice is armed
volatile uint8_t g_way = W_NONE, g_op = OP_SPIN;
volatile uint32_t g_us = 0;

// counters, written by core 1
volatile uint32_t g_done = 0, g_last_us = 0, g_max_us = 0, g_sum_us = 0;
volatile uint32_t g_entries = 0, g_fres = 0;
volatile uint32_t g_pending[4] = {0, 0, 0, 0};

// pacing, core 0 only
uint32_t c_left = 0, c_gap_ms = 0, c_next_ms = 0, c_armed_ms = 0, c_seen_done = 0;
uint32_t c_timeouts = 0, c_refused = 0;
bool c_flying = false;

// way c: the entries as they were, and the port that took the slice
typedef int (*ReadFn)(MZDevice*, uint8_t, uint8_t*, uint8_t);
ReadFn g_saved[256];
volatile uint32_t g_c_port = 0xFFFF;

// the storage read: its objects are no locals (4 KB stack)
DIR g_dir;
FILINFO g_fno;

RAM_FUNC int c_thunk(MZDevice* dev, uint8_t port, uint8_t* data, uint8_t hi) {
    // put every entry back first: one access takes the slice
    for (unsigned p = 0; p < 256; p++)
        if (MZDeviceManager::flatReadFn[p] == c_thunk) MZDeviceManager::flatReadFn[p] = g_saved[p];
    g_c_port = port;
    run_slice();
    return g_saved[port](dev, port, data, hi);
}

void arm_c() {
    for (unsigned p = 0; p < 256; p++) {
        ReadFn f = MZDeviceManager::flatReadFn[p];
        // an entry that still holds the thunk (core 1 ran a slice while this
        // loop was on its way: its restore overtook it) keeps its saved
        // original - saving the thunk itself would make it call itself
        if (!f || f == c_thunk || !MZDeviceManager::flatExwait[p]) continue;
        g_saved[p] = f;
        MZDeviceManager::flatReadFn[p] = c_thunk;
    }
}

void disarm_c() {
    for (unsigned p = 0; p < 256; p++)
        if (MZDeviceManager::flatReadFn[p] == c_thunk) MZDeviceManager::flatReadFn[p] = g_saved[p];
}

}  // namespace

void run_slice() {
    armed_b = false;
    const uint32_t t0 = time_us_32();
    if (g_op == OP_SPIN) {
        busy_wait_us_32(g_us);
    } else {
        uint32_t n = 0;
        FRESULT r = f_opendir(&g_dir, "sd:/");
        if (r == FR_OK) {
            while (n < 64 && (r = f_readdir(&g_dir, &g_fno)) == FR_OK && g_fno.fname[0]) n++;
            f_closedir(&g_dir);
        }
        g_entries = n;
        g_fres = r;
    }
    const uint32_t us = time_us_32() - t0;
    g_last_us = us;
    if (us > g_max_us) g_max_us = us;
    g_sum_us += us;
    g_done = g_done + 1;
}

void note_pending(int kind) {
    g_pending[kind & 3] = g_pending[kind & 3] + 1;
}

void request(Way way, Op op, uint32_t us, uint32_t n, uint32_t gap_ms) {
    if (way == W_NONE) { c_left = c_flying ? 1 : 0; return; }   // stop: the one in flight is the last
    if (c_flying || c_left) { c_refused++; return; }            // a series is running: way=x stops it
    if (us > 600000000) us = 600000000;     // 10 minutes: is the RAM refreshed without the Z80?
    if (n > 100000) n = 100000;
    g_way = way; g_op = op; g_us = us;
    g_max_us = 0; g_sum_us = 0; g_done = 0; c_seen_done = 0; c_timeouts = 0; c_refused = 0;
    for (auto& p : g_pending) p = 0;
    g_c_port = 0xFFFF;
    c_left = way == W_NONE ? 0 : n;
    c_gap_ms = gap_ms;
    c_next_ms = to_ms_since_boot(get_absolute_time());
}

void core0_poll() {
    const uint32_t now = to_ms_since_boot(get_absolute_time());
    if (c_flying) {
        if (g_done != c_seen_done) {            // core 1 ran it
            c_seen_done = g_done;
            c_flying = false;
            if (c_left) c_left--;
            c_next_ms = now + c_gap_ms;
        } else if (g_way != W_D && now - c_armed_ms > 3000) {   // nobody came by: the Z80 does not touch the card
            // (way d is not timed out: the idle branch always comes, and a
            // slice still wanted would run later and be counted in the next series)
            if (g_way == W_B) armed_b = false;
            if (g_way == W_C) disarm_c();
            c_timeouts++;
            c_flying = false;
            c_left = 0;
        }
        return;
    }
    if (!c_left || (int32_t)(now - c_next_ms) < 0) return;
    c_flying = true;
    c_armed_ms = now;
    __asm volatile("" ::: "memory");
    switch (g_way) {
    case W_B: armed_b = true; break;
    case W_C: arm_c(); break;
    case W_D: spike_request_stolen(); break;
    default: c_flying = false; c_left = 0; break;
    }
}

int json(char* out, size_t len) {
    const uint32_t done = g_done;
    return snprintf(out, len,
        "{\"way\":\"%c\",\"op\":\"%s\",\"us\":%lu,\"left\":%lu,\"done\":%lu,\"timeouts\":%lu,\"refused\":%lu,"
        "\"last_us\":%lu,\"max_us\":%lu,\"avg_us\":%lu,\"entries\":%lu,\"fres\":%lu,"
        "\"pending\":{\"none\":%lu,\"read\":%lu,\"read_unlistened\":%lu,\"write\":%lu},\"c_port\":%lu}\n",
        g_way == W_B ? 'b' : g_way == W_C ? 'c' : g_way == W_D ? 'd' : '-',
        g_op == OP_SPIN ? "spin" : "list",
        (unsigned long)g_us, (unsigned long)c_left, (unsigned long)done, (unsigned long)c_timeouts, (unsigned long)c_refused,
        (unsigned long)g_last_us, (unsigned long)g_max_us, (unsigned long)(done ? g_sum_us / done : 0),
        (unsigned long)g_entries, (unsigned long)g_fres,
        (unsigned long)g_pending[0], (unsigned long)g_pending[1], (unsigned long)g_pending[2], (unsigned long)g_pending[3],
        (unsigned long)g_c_port);
}

}  // namespace spike
