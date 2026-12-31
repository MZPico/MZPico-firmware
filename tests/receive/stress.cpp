// Stress (from the review of the "buffer goes back" fix): "core 0" asks and
// puts while "core 1" starts, polls, stops and tidies - thousands of
// sessions under the sanitizers. A free before core 0 let go of the ring
// shows as a race (TSan) or a use after free (ASan). FatFS is stubbed.
#include "receive.hpp"
#include "ff.h"
#include <atomic>
#include <thread>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
uint32_t rx_ms(void) { using namespace std::chrono; return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count(); }
uint32_t rx_random(void) { return 1234; }
extern "C" {
FRESULT f_stat(const TCHAR*, FILINFO*) { return FR_NO_FILE; }
FRESULT f_open(FIL*, const TCHAR*, BYTE) { return FR_OK; }
FRESULT f_close(FIL*) { return FR_OK; }
FRESULT f_write(FIL*, const void* p, UINT n, UINT* bw) { static volatile unsigned sink; unsigned s = 0; for (UINT i = 0; i < n; i++) s += ((const uint8_t*)p)[i]; sink = s; *bw = n; return FR_OK; }
FRESULT f_unlink(const TCHAR*) { return FR_OK; }
FRESULT f_rename(const TCHAR*, const TCHAR*) { return FR_OK; }
FRESULT f_expand(FIL*, FSIZE_t, BYTE) { return FR_OK; }
FRESULT f_lseek(FIL*, FSIZE_t) { return FR_OK; }
}
static std::atomic<bool> quit{false};
static unsigned long puts_ok, starts, busy, frees_by_tidy;
static void core0() {
    static uint8_t buf[1500]; memset(buf, 0x5A, sizeof(buf));
    unsigned k = 0;
    while (!quit) {
        rx::core0_poll();
        if (rx::is_open()) {
            if (rx::ask("a.mzf", 1u << 20, true, false)) {}
            if (rx::answer() == rx::OK) for (int i = 0; i < 8; i++) if (rx::put(buf, sizeof(buf))) puts_ok++;
            (void)rx::result();
            if (!(++k & 1023)) rx::give_up();
        }
    }
}
int main(int argc, char** argv) {
    const int secs = argc > 1 ? atoi(argv[1]) : 10;
    std::thread t(core0);
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(secs);
    unsigned r = 1;
    while (std::chrono::steady_clock::now() < end) {
        if (!rx::start("sd:/", "", false)) { busy++; rx::tidy(); continue; }
        starts++;
        r = r * 1103515245 + 12345;
        const unsigned polls = (r >> 16) % 400;
        for (unsigned i = 0; i < polls; i++) { rx::poll(); if (!(i & 15)) std::this_thread::yield(); }
        rx::stop(true);
        for (int i = 0; i < 50 && rx::holding(); i++) { rx::tidy(); if (!rx::holding()) frees_by_tidy++; }
    }
    quit = true; t.join();
    rx::stop(true);
    printf("starts %lu busy %lu puts %lu freed-by-tidy %lu\n", starts, busy, puts_ok, frees_by_tidy);
    return 0;
}
